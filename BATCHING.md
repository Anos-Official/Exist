# EXA v0.7 — bulk structural batches

> For current syntax and semantics, use the [complete EXA 1.4.1 language reference](LANGUAGE.md). This feature note provides background; the complete reference takes precedence if details differ.

> v0.8: use `--native` to force the original native backend; `--run` now enables [adaptive execution](ADAPTIVE.md).

A batch is a named flat array of immutable structural root handles, with no
coroutine or task per item. The controller performs one ordered root rewrite
on each input occurrence, preserving no-match inputs and result order.
Batch operations are synchronous, and do not advance Frontier logical time.
They work with the ordinary rule language.

```
workers 4
rule Job(A, $x) => Out($x)
rule Job($kind, $x) => Other($kind, $x)

batch jobs = [Job(A, X), Job(B, Y), Missing]
batchapply jobs into results
batchshow results
batchget results 0 into selected
batchrepeat many = 100000 Job(A, Shared)
batchapply many
```

## Commands

- `batch NAME = [TERM, TERM, ...]`: create or replace a batch (empty valid).
- `batchrepeat NAME = COUNT TERM`: repeat one immutable handle.
- `batchpush NAME TERM`: append one ground term.
- `batchpushslot NAME SLOT`: append an existing slot's immutable root.
- `batchapply SOURCE [into DEST]`: execute one root rewrite per item;
  without DEST replace SOURCE. A missing match leaves the item unchanged.
- `batchget NAME INDEX into SLOT`: publish a zero-based item to a slot;
  normal Frontier wakeups apply.
- `batchshow NAME [LIMIT]`: print up to LIMIT entries (default 32).
- `batchstats`: last operation's item count, unique handles, logical
  matches, tiles, native calls, and newly emitted chunks.
- `batchdrop NAME`: remove batch roots, allowing subsequent collection.

Unlike `step`, batchapply does not traverse nested children or normalize to
a fixed point. Repeat it to perform more rounds. Batch items are independent;
there are no side effects between entries. All batch roots participate in
ordinary `collect`. Limits: one million entries per batch, two million
entries across all batches, and the arena's existing node limit.

## Execution layout

The controller deduplicates identical input handles via a dense index, so
the same immutable value is evaluated once and scattered into original
positions. Structurally equal but separately allocated handles are distinct.
Rules are pure structural transformations; the sharing is unobservable in
structural equality. Logical match count includes every occurrence.

Inputs are dispatched by root tag and arity to cached ordered rule groups,
including wildcard rules at original source priority. Native mode emits
materializing x64 rule chunks in parallel and seals generated code in one
mapping. Each tile gets a private register file, native context, and staged
allocation storage. The shared arena is read-only throughout the barrier.
Portable bytecode uses the same staged allocation path, and the interpreter
is a sequential semantic reference. No-match and root-capture results need
no construction.

Each tile handles up to 256 distinct items. A barrier admits at most 8192
items, reduced for rules with large RHS expressions to bound staging to
262144 nodes (roughly 5 MiB of node records, excluding capacity/metadata).
The controller remaps local references in input order and finally scatters
results. The destination is replaced only after all tiles succeed; an error
may leave unreachable allocations for later GC but not partial results.
The materialized root also benefits from the hot immutable record cache.

Native plans are cached for up to 128 root shapes, 128 chunks and 8 MiB
of emitted bytes per rule revision. Overflow, oversized rule buckets and
unavailable executable memory fall back to portable IR. Rule registration
invalidates the cache. Worker reconfiguration changes execution width but
does not invalidate code. No adaptive backend selection is implemented.

## Performance methodology

The executable compares scalar native rewriting with bulk bytecode and bulk
native at 1/2/4 lanes, using matching inputs and identical checksums. It
reports distinct-handle workloads separately from repeated-handle workloads:
deduplication can remove almost all repeated computation, but is not the
same as accelerating each individual transition. Timings include planning,
deduplication, worker barriers, result construction and ordered scatter;
warmup is timed separately (the scalar JIT is fully warmed). Native C++ is not the comparison
baseline. Tiny batches may be slower than scalar execution.

## Measured results

Hosted Linux x86-64, GCC 14.2, median of seven warmed runs; 100,000 items.

| Workload | Scalar native | Batch native 1 lane | Batch native 4 lanes |
|---|---:|---:|---:|
| Distinct handles, 64 rules | 45.812 ms | 6.019 ms | 4.294 ms |
| Repeated handles, 64 unique | 45.764 ms | 0.304 ms | 0.327 ms |
| Distinct handles, single capture rule | 2.325 ms | 1.122 ms | 1.546 ms |

The complex distinct-handle case is about 10.7x faster than scalar native
and the repeated-handle case is about 151x faster by eliminating duplicate
work. Four lanes are slower than one on the simple capture rule. These
workload-specific measurements do not imply guaranteed speedups for
arbitrary rules, nor superiority over native C++ implementations.

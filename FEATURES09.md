# EXA 0.9 — architecture expansion

> For current syntax and semantics, use the [complete EXA 1.4.1 language reference](LANGUAGE.md). This feature note provides background; the complete reference takes precedence if details differ.
 
For the follow-up and updated boundaries, see [FEATURES091.md](FEATURES091.md).

This milestone retains the v0.8 controller and adds working versions of the
following interfaces. It is **not yet a complete feature freeze**. The
remaining roadmap is listed at the end. Run `feature09.exa` for an integrated
example; `--test` includes the new regression checks.

## Execution, state and memory

- Guarded multi-rewrite traces compose up to 16 root transitions when the
  engine can prove unique matching rules and subsequent matches. A guard
  failure uses the normal engine; the trace respects the logical rewrite
  budget and is invalidated when rules are added. Native and adaptive modes
  can emit x64 code; bytecode has a portable equivalent.
- `tracecompile TERM` requests a safe trace; `tracecode TERM` dumps generated
  machine-code bytes when available. Single `step` still exposes one rewrite.
- `branch NAME on SLOT,SLOT,...` captures immutable roots and versions.
  `branchset NAME SLOT = TERM`, `branchrun NAME SLOT`, and
  `branchshow NAME SLOT` operate in isolation. `merge NAME` commits up to
  1024 changed roots only if the entire read set is unchanged; conflict
  retains the branch. `discard NAME` drops it.
- `pin NAME TERM` / `unpin NAME`; `region NAME TERM` / `release NAME`
  retain or release GC roots. Regions are named lifetime groups, not separate
  physical allocators.
- `intern SLOT TERM` reuses a structurally identical live term where possible;
  `hash TERM` reports its structural hash. Cache is cleared on collection.
- `collectminor` collects unreachable young nodes and promotes survivors;
  `collect` collects both generations. Old roots are still scanned.
  `memorylimit COUNT` bounds live structural nodes (not all process memory).

## Flow, Fold and Depth

```text
rule Transform($x) => B($x)
slot input = A
flowinput source on input
flownode result = Transform on source
flowrun result into output
flowrun result
batch sequence = [A,B,C]
rule Append($x,$y) => Pair($x,$y)
fold sequence using Append from Seed into output
search find = Tree(Deep(Hit(A)),Hit(B)) until Hit($x) bfs
searchpump find 100
searchget find into output
searchpump find 100
searchcancel find
```

Flow is an append-only DAG of slot inputs and rule-root transformations,
evaluated by dependency layers using the existing batch executor. Unneeded
nodes are skipped. Exact input handles and rule revision guard cached results.
`flowshow NAME` reads the previous result, `flowclear` drops the graph.
Fold is strictly ordered. Search supports `dfs`, `bfs`, `priority` (lowest
integer atom returned by `Rank(state)` first), `expand` (existing
`Expand(state) => Branch(...)` protocol), `unique`, `levels N` and
`prune PATTERN`. Each pump is bounded; matching branches are terminal, and
later pumps continue through the remaining frontier. Search sessions keep
their roots alive. Rule changes invalidate sessions. Old parallel Depth
remains available; the new resumable search is currently serial.

## Typed payloads and Fields

The payload bank is separate from the structural arena; values are immutable,
and copies share storage. `data NAME = int N` also accepts `float N`,
`bool true|false`, `string "text"`, and `buffer "bytes"`.
`dataop DEST OP A B` performs checked operations (integers: add/sub/mul/div,
floating point: arithmetic, booleans: and/or, strings: add; equality is also
supported). `datacopy SRC DEST`, `datadrop NAME`, `datashow NAME` and
`datatoslot NAME into SLOT` provide inspection and a scalar atom bridge.
`record NAME FIELD=VALUE,...` stores references to immutable payloads;
`recordget RECORD FIELD DEST` retrieves one.

Fields are dense signed 64-bit integer arrays (1xN for vectors), with checked
arithmetic. Operations never publish partial outputs on arithmetic failure.
```text
field grid 3 3 1
fieldset grid 1 1 9
fieldmap grid mapped mul 3
fieldzip grid mapped result add
fieldstencil grid neighbors
fieldregion grid corner 0 0 2 2
fieldget grid 1 1 scalar
fieldsum result total
field a 2 3 2
field b 3 2 3
fieldmatmul a b product
fieldconvolve grid corner convolution
datashow total
```
Stencil sums the four orthogonal neighbors. Convolution is zero-padded
cross-correlation with the supplied kernel; matrix multiplication checks
dimensions. Independent tiles use the existing lane pool. Fields do not
currently receive native SIMD code.

## Controller events and groups

- `priority TASK N [DEADLINE_TICK]` (N from -100 to 100) enables scheduling
  by priority with aging and a deadline hint. The priority path schedules
  serially; it does not provide hard real-time guarantees.
- `taskgroup TASK GROUP`, `groupcancel GROUP`, `groupdone GROUP`.
  Spawns inherit group, priority and deadline from parents.
- `join TASK into SLOT` publishes a completed continuation or reports
  pending/failed; this is a polling command.
- `channel NAME CAPACITY on SLOT` creates a bounded rooted FIFO with a
  Count notification slot. `send NAME TERM` reports sent/full;
  `recv NAME into SLOT` reports received/empty.
- `pulse SLOT TERM` publishes a unique sequenced Pulse event even when
  the payload is unchanged.

## Host, modules and inspection

`module NAME` qualifies structural symbols (protocol symbols excluded);
`import "relative.exa"` loads a module once, resolving from the calling
file's directory and detecting import cycles. Imports are trusted source
code, not a security boundary.

File reads and writes are disabled unless the host opts in:
```sh
./exa --run script.exa --allow-files /path/to/workspace
```
`fileload "name" DEST` and `filesave BUFFER "name"` exchange up to 1 MiB.
Canonical path checks restrict the intended directory. This is not an OS
sandbox against concurrent filesystem mutation. `clock DEST` exposes a
monotonic host time in milliseconds. `hostcall reverse INPUT OUTPUT`
demonstrates the registered buffer callback ABI in `exa_adapter.h`.
Only host-registered callbacks are allowed. No dynamic library loading.

`saveimage "rules.exi"` and `loadimage "rules.exi"` require file capability.
Portable images serialize rule ASTs and symbolic compiled instruction
descriptions. Loading validates by rebuilding in an isolated temporary
engine before registering rules in source order. Images are not executable
machine code, nor do they eliminate runtime compilation. Treat inputs as
trusted; the verification is not a sandbox.

`journal NAME TERM LIMIT` records logical rewrite states;
`replay NAME` checks their equality against current rules.
`analyze` counts exact-pattern rule shadowing; `profile` prints memory,
trace and Frontier counters.

## Remaining feature-freeze work

The following planned capabilities are not fully implemented and should be
settled in the 0.9 line before beginning the performance-only v1.0:
- General hot traces spanning loops and nested/data-dependent rewrites,
  persisted native/AOT output and richer deoptimization.
- Automatic batching of unrelated sequential commands and cross-batch
  fusion (Flow automatically batches only dependencies on a layer).
- Fully integrated typed values in structural rule IR, float/vector SIMD
  Fields and richer map/record operations.
- Optimized remembered sets, independent region allocators, global
  resource accounting and per-system resource budgets.
- Parallel resumable Depth, generalized constraint solving and
  incremental search; priority search is a serial frontier.
- Multi-slot transaction proposals beyond the existing three-slot Strand
  protocol, automatic retries/speculative conflict resolution, atomic
  channel/slot commits under resource exhaustion, coroutine-native joins,
  priority-aware work stealing and hard deadline handling.
- Asynchronous networking/device/graphics/audio adapters and comprehensive
  dynamic C interoperability, isolation and permissions beyond the current
  capability-gated file and registered callback interface.
- ARM64, WASM and GPU code generation; portable rule images are not an AOT
  backend.
- Explicit module exports/private scopes and richer rule guards, full
  disassembly, visual tooling, complete multi-event deterministic replay.

## Verification

See RESULTS.txt for the full native regression output and benchmark run.
Portable ASan/UBSan also runs the complete non-native test suite. All seven
CLI examples execute in all four backends. The new examples do not replace
the pre-existing tests. Windows/MSVC was not run on this host.

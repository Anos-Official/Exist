# EXA 0.9.1 — feature-freeze follow-up

> For current syntax and semantics, use the [complete EXA 1.4.1 language reference](LANGUAGE.md). This feature note provides background; the complete reference takes precedence if details differ.

This update extends v0.9 without changing existing script semantics by default.
See `feature091.exa` and `integration091.py`.

## Guarded execution and typed scalars

The trace compiler selects the first actually matching rule for the observed
root shape, composes up to 16 proven leftmost rewrites (including nested
constructors and bounded cycles), and checks every earlier source-priority
candidate before invoking the compiled guard. Ambiguous symbolic captures
stop compilation; failures fall back to normal dispatch. A logical rewrite
budget is charged for each constituent operation. Intrinsics disable traces
rather than risk skipping a typed operation.

```text
rule Pair($x,$y) when $x == $y => Same($x)
rule Pair($x,$y) => Different($x,$y)
intrinsics on
rule Double($x) => Compute(mul,$x,Int(2))
run Double(Int(21))
run Compute(lt,Float(1.5),Float(2.5))
intrinsics off
```

Equality guards lower to repeated-variable tests, preserving source priority
in native, portable, batch, Depth, and offline backends. The opt-in Compute
primitive handles checked Int arithmetic and comparisons, Float arithmetic
and comparisons, Bool operators. Operands are structural values and can be
matched, stored, captured and returned by user rules. If an operand is not yet
a scalar, normal nested reduction can continue. User rules take precedence.
Typed-mode batches use the scalar fallback for consistency; offline rule
exports reject typed mode for now.

`floatfield NAME ROWS COLS VALUE`, `floatmap SRC DST OP VALUE`,
`floatzip LEFT RIGHT DST OP`, `floatsum SRC DEST` add dense f64 Fields.
SSE2 processes two doubles per iteration on supported x86 platforms; portable
scalar loops handle other targets and tails. Nonfinite results do not publish.
`recordset SRC KEY VALUE DEST` adds copy-on-write record fields.

Minor GC avoids traversing descendants of already promoted immutable nodes.
A parent cannot be older than any child: construction only references existing
children and promotion traverses the reachable graph.

## Concurrency and search

`speculation on` opts into overlapping Strand proposals. All read-set
versions are captured at wave planning; stale proposals are discarded and
rerun in deterministic commit order. `speculation off` restores the disjoint
wave policy. Priority scheduling can run same-age, same-priority ready cohorts
in parallel when there are no pending timers/parked/joined tasks; mixed
priority cohorts retain serial scheduling. Deadlines remain logical hints.
No OS hard real-time guarantee is implied.

```text
rule Resume(Parent) => Commit(Join(child,Continue))
rule Resume(Child) => Commit(Done(Result))
rule Resume(Joined($value,Continue)) => Commit(Done($value))
spawn parent = Parent
spawn child = Child
pump 10
```

Join is a real suspended coroutine directive. A successful target supplies
`Joined(result,continuation)`; cancellation/fault supplies
`JoinFailed(continuation)`. Self/cyclic joins fault before publication.
Waiters use a target-indexed wake list. Explicit `join TASK into SLOT` stays
available for controller-side inspection.

Wide transactions use a linked list of declared slots (up to 1024), with
`TxnCons(value,tail)` / `TxnNil`. Example for four slots:

```text
slot a = A
slot b = B
slot c = C
slot d = D
rule ResumeTxn(Rotate,TxnCons($a,TxnCons($b,TxnCons($c,TxnCons($d,TxnNil))))) => CommitTxn(Done(OK),TxnCons($b,TxnCons($c,TxnCons($d,TxnCons($a,TxnNil)))))
transaction rotate = Rotate on a,b,c,d
pump 1
```

The controller validates the complete result list and continuation before any
slot commit. Wide tasks run serially; the original compact three-slot Strand
ABI retains its parallel fast path. Forks inherit wide mode.

Resumable BFS now automatically previews a bounded FIFO prefix using the lane
pool, including rule-generated branch expansion in private overlays. Only
consumed expansions are imported in original BFS order. Deduplication, prune,
visit budgets, ties and continued matches retain serial semantics. DFS and
priority frontier ordering remain serial. Existing parallel Depth remains.

`applymany SLOT,SLOT,...` batches independent root rewrites and atomically
publishes results. `batchchain SRC DST ROUNDS` runs multiple batch rounds
without exposing intermediate named batches. Ordinary sequential commands
retain their individual publication boundaries.

Channels preallocate Count terms before changing queues. Receive creates or
updates both the result and Count signal in a single validated publication.
Logical arena exhaustion leaves both the message and signal unchanged.
Allocation failures inside external observers are not transactional.

## Offline targets

```text
rule Wrap($x) => Box($x)
emitcpp "program.cpp"
emitwasm "program.wasm"
emitgpu mul "field.wgsl"
```

Run with `--allow-files ROOT`. Outputs:
- **C++ AOT**: standalone translation unit with direct specialized native
  rule functions, no EXA runtime compiler. Compile with
  `g++ -std=c++17 -O3 program.cpp -o program` and run
  `./program 'Wrap(A)'`. Portable C++17 is also a cross-compilation path
  for ARM64 (requires external toolchain; not run in this environment).
- **WASM**: actual wasm32 binary containing direct compiled match/build
  instructions. It imports a four-function immutable-arena host ABI and
  embeds its symbol table. Run
  `node wasm_host.js program.wasm 'Wrap(A)'`. The JS host provides arena,
  parser, ordered nested traversal and display, not the rewrite-rule logic.
- **GPU**: WGSL f32 Field arithmetic compute shader plus `gpu_host.js`,
  a WebGPU dispatch/readback helper for a supplied GPUDevice. Device
  execution requires WebGPU hardware/runtime; this environment only verifies
  shader emission, not GPU execution. f32 GPU data is distinct from f64 CPU
  Fields. This is not arbitrary structural-rule GPU lowering.

Native AOT and WASM support ordinary structural rules and equality guards,
not the full interactive controller, typed-mode intrinsics, or host effects.

## Host capabilities

Async jobs are bounded to 16 outstanding requests. Submit then use
`hostpoll JOB DEST` (nonblocking) or `hostwait JOB DEST` (blocking).
Results are data-bank buffers; runtime exceptions are surfaced when the
result is retrieved.

`asyncread JOB "file"`, `asyncwrite JOB BUFFER "file"`,
`asynccall JOB ADAPTER BUFFER`, `asyncnetwork JOB BUFFER`.
File capability is still required. TCP is restricted to an explicitly
granted IPv4 loopback port (`--allow-loopback PORT`). Requests send the buffer,
half-close, and read until peer EOF with bounded payloads and socket idle
timeouts. This is an experimental host adapter, not a general Internet
network stack. Host callbacks must be thread-safe.

`--adapter NAME PATH` loads a trusted native shared library explicitly chosen
by the host, with the exported C function `exa_adapter_call` matching
`exa_buffer_adapter` in `exa_adapter.h`. The script cannot load a new library
itself. Native libraries execute with the host's privileges; they are not
sandboxed. This interface permits device adapters, but no particular graphics
or audio device driver is included.

## Modules and diagnostics

Within a module, `export Name,Other` enables an allowlist of external symbols,
and `private Name` hides individual symbols. Declare visibility before
external use. Modules without explicit exports retain v0.9's public-by-default
behavior. Rules can expose internal behavior through public entry points.
This is parser visibility, not a security sandbox.

`disasm` lists register IR tests, equality checks, builds and returns.
`frontierdot "graph.dot"` exports task-slot dependencies and join relations
for Graphviz. `auditstart`, `auditverify`, `auditstop` record atomic slot
publications and replay their versions into an isolated state map. GC retains
the journal roots; replay compares final state to the actual slot bank. The
audit does not re-execute timers, external I/O or thread scheduling.

## Verification and remaining boundaries

The portable build and native x64 build are exercised by the test suite.
`integration091.py` runs all CLI examples across all modes and independently
compiles native AOT, executes WebAssembly, compiles a C adapter and tests real
loopback TCP. The external integration path requires Linux, g++, gcc, Node
and Python. `--skip-external` only runs the CLI and output-generation checks.

Before a strict feature freeze, remaining substantial targets are:
- General data-dependent trace formation, full loop recognition and deopt,
  automatic sequential-command batching and cross-batch fusion.
- More sophisticated allocators and process-wide/per-system resource limits.
- True incremental/constraint search and parallel priority/DFS continuation,
  unrestricted priority-sensitive work stealing, parallel wide transactions.
- Integrated unboxed typed values (the present scalars are structural
  wrappers and compute primitives), wider SIMD and typed offline exports.
- Actual ARM64 JIT and verified cross-compiled ARM64 execution, full runtime
  WASM controller, verified GPU execution and arbitrary GPU rewrite lowering.
- General network endpoints, asynchronous concrete device/audio/graphics
  adapters, sandboxed foreign code, fully deterministic host/timer replay.
- Full machine-code disassembly / interactive visualization, broader guards
  and module linkage validation.

These are explicit implementation boundaries, not hidden TODO stubs.

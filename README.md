# EXA 1.4.1 — Exchange Architecture (Exist)

**Start here:** [Complete EXA 1.4.1 Language Reference](LANGUAGE.md) — every command, literal, evaluation rule, typed operation, context and error contract in one manual. [Tutorial](TUTORIAL.md) is the learning path. Older feature notes are historical; the complete reference takes precedence.

EXA 1.4.1 fixes semantic and interoperability gaps: exact rewrite budgets, typed data bridges, intrinsic-aware Flow/search caches, typed images, float Field parity, module reset, and task Gate directives. Run `semantic141.exa`; see [SEMANTICS141.md](SEMANTICS141.md) for migration notes.

EXA 1.4 adds resolved structural control flow, lazy Gates, bounded numeric loops, explicit normalization, computed batch indexes and snapshot-safe batch replacement. See [GATES.md](GATES.md) and `gates.exa`.

EXA 1.3 adds cooperative Modifier teams and concurrent pipeline waves with shared dispatch, cross-pipeline deduplication and atomic output publication. See [CONCURRENT_PIPELINES.md](CONCURRENT_PIPELINES.md) and run `modifier_concurrent.exa`.

EXA 1.2 adds dynamic Modifier pools, automatic four-role pipelines, and structured EXA source with blocks, repeat, slot references and assertions. Start with [TUTORIAL.md](TUTORIAL.md), [LANGUAGE.md](LANGUAGE.md), and `language.exa`.

EXA 1.1 introduces controller-owned Modifiers: Worker (bulk computation), Banker (immutable storage and transformation memo), Porter (shared-reference transfer), and Director (bounded event routing). See [MODIFIERS.md](MODIFIERS.md) and run `modifiers.exa`.

EXA 1.0 is a performance-only release: DAG-aware structural equality, deep ordered rule discrimination, exact proven-result caching, lower-overhead allocation and collection, optimized batch publication and SIMD/checked integer Fields. See [PERFORMANCE10.md](PERFORMANCE10.md).

EXA 0.9.2 adds observed traces, fused and automatic batching, unboxed scalar leaves, parallel wide transactions, incremental constraint search, typed offline exports, ARM64 JIT generation, structural GPU shaders, host replay, explicit network endpoints, isolated rule-image execution and device encoders. See [FEATURES092.md](FEATURES092.md) for exact capabilities and hardware validation boundaries.

EXA 0.9.1 adds guarded nested/loop traces, ordered parallel resumable BFS, coroutine joins, speculative Strands, wide transactions, typed arithmetic and SIMD Fields, C++ AOT/WASM output, GPU Field shader generation, asynchronous host adapters, module visibility and publication journals. See [FEATURES091.md](FEATURES091.md) and run `feature091.exa`.

EXA 0.9 expands the controller with guarded native traces, versioned branches, generational collection, Flow/Fold, resumable searches, typed Fields, groups, channels, modules, verified portable rule images, and capability-gated host adapters. See [FEATURES09.md](FEATURES09.md) for usage and the remaining feature-freeze requirements. Run `feature09.exa`.

EXA 0.8 introduces the adaptive controller: rule-proven specialization, hotness-based scalar tiering, and observed-cost selection of batch/Strand/Depth execution widths. See [ADAPTIVE.md](ADAPTIVE.md) and run `adaptive.exa`.

EXA 0.7 adds first-class ordered bulk structural batches, native batch rule groups, exact-handle deduplication and tiled execution. See [BATCHING.md](BATCHING.md) and run `batch.exa`.

EXA 0.6 adds parallel x64 Strand compilation/execution and ordered parallel Depth. See [PARALLEL.md](PARALLEL.md) and run `parallel.exa`.

EXA 0.5 adds Strands (deterministically committed parallel continuation proposals) and Depth (goal-directed structural and rule-generated branching). See [CONCURRENCY_DEPTH.md](CONCURRENCY_DEPTH.md) and run `concurrency.exa`.

A single-controller experimental computational model in which user-defined structural transformations are the public instruction interface. EXA 0.4 adds Frontier scheduling and structural coroutines atop the v0.3 performance milestone: actual x86-64 native code generation, adaptive rule-group compilation, safe fusion, allocation elimination, and compact/shared structural memory. It remains CPU-hosted software, not a fabricated alternative CPU.

## Build and run

Windows x64, Developer PowerShell, Visual Studio C++ Build Tools and CMake:

```powershell
git pull
cmake -S . -B build
cmake --build build --config Release
.\build\Release\exa.exe
.\build\Release\exa.exe --test
.\build\Release\exa.exe --run examples.exa
.\build\Release\exa.exe --bytecode examples.exa
.\build\Release\exa.exe --interpret examples.exa
ctest --test-dir build -C Release --output-on-failure
```

Linux x64, GCC or Clang:

```sh
g++ -std=c++17 -O3 -pthread -Wall -Wextra -Wpedantic main.cpp -ldl -o exa
./exa
./exa --test
./exa --run examples.exa
./exa --bytecode examples.exa
./exa --interpret examples.exa
```

No external libraries or separate compiler processes are required. Native generation uses Win64 and Linux System V x64 ABIs. Other platforms use the bytecode fallback. The native compiler can be disabled explicitly with `cmake -S . -B build -DEXA_ENABLE_NATIVE=OFF` (or `-DEXA_DISABLE_NATIVE` for direct GCC builds). The Win64 calling convention was exercised under GCC on Linux using `-DEXA_TEST_WIN64_ABI` (MS ABI simulation), including native calls and grouped dispatch. Actual Windows OS allocation APIs and the MSVC build were not executed here.

The default benchmark covers 1,000,000 Rule 110 transitions, 100,000 stack transactions, 20,000 normalizations of a 32-rule chain, sparse/dense wakeups of 2,048 parked coroutines, up to 128 deep structural comparisons on 1, 2 and 4 worker lanes, plus native compilation/execution, parallel structural/generative Depth and bulk batches (up to 100,000 items) and adaptive execution comparisons. A numeric argument changes the first workload (1–20 million); the other workloads are capped at 100,000, 20,000 and 2,048 respectively. `--test` runs correctness tests without timing. `--run` (or `--adaptive`) selects the adaptive controller, `--native` forces the original native/JIT backend, `--bytecode` forces portable compiled rules, and `--interpret` forces the reference tree interpreter.

## Programming model (unchanged)

```text
rule Add(Zero, $b) => $b
rule Add(S($a), $b) => S(Add($a, $b))
run Add(S(S(Zero)), S(Zero))
```

Result: `S(S(S(Zero)))`. One command per line; comments start with `#`. Variables are local to rules and repeated variables require structural equality. Replacement variables must be bound on the left. Source order determines the first matching rule. Normalization is leftmost-outermost; `step TERM` exposes one logical rewrite, `run TERM` normalizes up to its budget.

```text
rule World(Packet($data), $inbox) => World(Empty, Cons($data, $inbox))
slot network = Packet(Hello)
slot storage = Nil
exchange network storage
show network
show storage
collect
```

| Command | Behavior |
|---|---|
| `slot NAME = TERM` | Create/replace persistent addressed state |
| `show NAME` | Print current state |
| `apply NAME` | Apply a single root-level rule |
| `reduce NAME` | Normalize named state |
| `exchange A B` | Root rewrite of virtual World(A-state,B-state); publish both children only after validation |
| `collect` | Reclaim unreachable non-atom nodes, keeping named roots and their descendants |

No-match exchanges leave both slots unchanged. Invalid output shape or duplicate slot names are rejected. This is single-controller logical atomicity, not external device or filesystem atomicity. Storage diagnostics may differ between backends; symbolic behavior is preserved.

## Frontier scheduling (introduced in v0.4)

A coroutine is an ordinary continuation term plus the names of up to three system slots. A scheduled turn uses the same controller and native projection path as any other transformation: `Resume(continuation, slots...) => Commit(directive, new_slots...)`.

```text
rule Resume(Receive, Packet($x)) => Commit(Done($x), Empty)
slot network = Empty
spawn receiver = Receive on network
pump 1
task receiver
slot network = Packet(Hello)
pump 1
task receiver
```

The first attempt has no matching rule, so the coroutine suspends without polling. The subsequent publication wakes only the subscribed coroutine; the second attempt consumes the packet and completes. The continuation is an arena root, so a parked coroutine has no private native execution stack.

Use `Yield(next)`, `Wait(next)`, `After(ticks,next)`, `Done(result)`, or `Fork(parent,child)` as the first child of Commit. Read [SCHEDULING.md](SCHEDULING.md) for the full grammar, deterministic scheduling/transaction semantics, lifecycle, complexity, prior art, and benchmark methodology. Run `exa --run scheduler.exa` (Windows: `.\build\Release\exa.exe --run scheduler.exa`) to see a timer, automatic blocking, atomic packet transfer, forking, cancellation and GC.

## Performance architecture

### Native compilation

The original AST and v0.2 register IR are retained as correctness references. The default backend begins with indexed bytecode and specializes hot execution. After 64 rule attempts, the compiler emits actual x64 code for tag/arity comparisons, child loads, variable captures, repeated-variable equality and postorder output construction. This is not a finite truth-table lookup or a conventional CPU interpreter. Complex equality and arena allocation call C++ helpers; pure matching and register movement are generated instructions.

For eligible projected record calls, an entire ordered group of 2–16 rules with the same root and output shape is compiled after 64 calls. One native entry performs ordered matching and output construction. A mismatch branches to the next compiled rule. The input/output envelope is held in the caller's registers/context instead of allocated in the arena. This is a general record-consumer optimization, not a hardcoded stack operation.

Executable code is generated from validated IR templates into writable pages, then switched to read/execute permissions (W^X) before execution. Code size is limited by rule/register budgets and the engine has a lifetime cap of 64 native compilations; native group cache holds eight entries. If executable allocation or layout checks fail, the engine continues via portable bytecode. Generated pages are released on destruction/eviction. Helpers catch exceptions before they can unwind across generated frames; errors are rethrown in C++ after return. The emitter uses no external assembly or compiler libraries.

### Adaptive dispatch

The controller uses a bounded dense root index for small symbol IDs, sparse lookup for other symbols, and an exact 64-entry child-shape cache. Where the first applicable rule is proven by shape alone and returns a constant atom, the adaptive backend returns that atom directly; it need not generate or execute code. Deep checks and repeated variables still require matching. Root wildcards retain insertion priority and bypass unsafe fast paths. Adding rules invalidates shape, fusion and group caches.

### Safe fusion and allocation elimination

- **Projected transformations:** when a consumer specifies a record output and the compiled rule can prove the input/output envelope is unobservable, it passes input children directly and returns output children without constructing either wrapper. Otherwise it materializes the whole term and performs normal semantics. World exchanges use this path.
- **Terminating atomic chains:** normalize can memoize a fully known chain of atom-to-atom rules that ends at a normal form. The plan counts every logical step, rejects cycles, checks the original execution budget and invalidates on rule additions. Observably individual `step` calls still execute one rewrite. Arbitrary recursive rewrite fusion is intentionally not claimed.
- **Grouped native dispatch:** compiles several ordered projected rules into one callable native program, eliminating repeated host dispatch and wrapper allocation.

### Compact memory and hot record sharing

Node storage packs the 29-bit symbol and 3-bit arity into one word, followed by four 32-bit child handles: 20 bytes vs v0.2's 24 bytes. The backend checks the required bit layout before generating machine code. Immutable hot unary/binary records from generated rules are additionally shared through a bounded 256-entry exact constructor cache. Other node shapes use the general arena; this is shape-specific reuse and header packing, not an arbitrary per-type unboxed memory layout. The cache is cleared before reclamation, and correctness does not rely on handle equality.

Garbage collection remains explicit mark/sweep with stable live handles and free-list reuse. All C++ held roots must be supplied at collection safe points; stale IDs may alias reused storage. CLI collection sees all named slots and interned atoms. Node slots are retained rather than returned to the operating system. Raw handles are not exposed in rule files.

## Verification and measurements

`RESULTS.txt` contains an actual GCC hosted Linux x64 run; `RESULTS_v0.1.txt`, `RESULTS_v0.2.txt` and `RESULTS_v0.3.txt` preserve prior measurements. Correctness checks cover the original model, 2,000 differential cases comparing interpreter/bytecode/native execution, actual generated-code execution, native wildcard rules, hot group dispatch and invalidation, GC, hot record sharing, projection fallback/shape rejection, fusion budgets/cycles, and all finite truth-table outputs. The three CLI backends are tested for matching symbolic output; GC counts can differ. The native-disabled fallback, ASan/UBSan (leak detection disabled), and simulated Win64 ABI builds also passed. `RESULTS.txt` includes a fresh v0.2 run on the same host.

- **Rule 110:** the same packed inputs and checksum as before, seven measured runs after warmup; the native JIT row deliberately forces generated code even when shape-proven constant dispatch is cheaper, and the adaptive-dispatch row demonstrates the existing shape-proven constant path (also used by the v0.8 policy). Prebuilt roots, input generation and JIT warmup are excluded from these timings. The finite specialization is still measured separately. Native C++ logic and lookup remain the baseline.
- **Stateful stack:** same deterministic operation stream, 35 rules, rolling checksum and baseline as v0.2. Fresh setup per run is recorded separately. Adaptive compilation, record allocations and periodic GC every 1,024 transactions are included in the timed region. Projected rows use the same rule semantics with an explicit consumer output shape, not handwritten stack instructions.
- **Atomic chain:** hot-cache repeated normalization of a 32-rule terminating chain. The fused row reuses the proven complete plan. This illustrates repeated work removal, not a generic native speedup.
- Node storage is logical allocated slots times sizeof(Node), not total process RAM. Native emitted code byte counts exclude OS page rounding, native context, dispatch metadata, other heap overhead and stack space. Native C++ remains the strongest compute baseline, not an interpreter. Frontier's separate scheduler benchmark compares dependency-indexed publication against scanning the parked-task set using the same transformation backend.

## Limits

Single-controller with bounded parallel planning; trusted rule files only, not a complete security sandbox. Native code generation is x64-specific and depends on executable-memory policy. The compiler has bounded registers (1,024), four children per node, 16 variables, 64-level rule depth, 512-level traversal depth, one million arena slots, and a 1,000-step normalization budget. Ordinary compiled/native contexts and cache state are controller-only; Strand workers use private register files, immutable shared rule/arena reads, and local staged allocation for native and bytecode execution. No hardware backend, automated cross-platform performance tuner, arbitrary recursive fusion, SIMD compiler or full typed memory-layout inference is implemented. Frontier has logical time rather than real-time deadlines; Strands employ real host threads for eligible planning but serialize all publication; it retains a fixed three-slot turn boundary and requires explicit safe-point collection. EXA remains slower than optimized native C++ on the measured general workloads. The relevant goal is reducing total work, not claiming silicon-level superiority from hosted benchmark results.

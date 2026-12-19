# EXA 0.2 — Exchange Architecture (Exist)

EXA is an experimental CPU-hosted alternative computational model: a single controller changes structured state using user-defined rules, rather than exposing a fixed arithmetic/branch ISA. It is not silicon or a conventional CPU emulator performance claim. The software has no external dependencies and uses C++17.

## Build and run

Windows, from Developer PowerShell inside this repository (Visual Studio C++ Build Tools and CMake):

```powershell
cmake -S . -B build
cmake --build build --config Release
.\build\Release\exa.exe
.\build\Release\exa.exe --test
.\build\Release\exa.exe --run examples.exa
.\build\Release\exa.exe --interpret examples.exa
ctest --test-dir build -C Release --output-on-failure
```

GCC/Clang on Linux/macOS (or MinGW):

```sh
g++ -std=c++17 -O3 -Wall -Wextra -Wpedantic main.cpp -o exa
./exa
./exa --test
./exa --run examples.exa
./exa --interpret examples.exa
./exa 5000000
```

Default execution runs tests and benchmarks one million Rule 110 transitions and 100,000 stack transactions. The numeric argument changes the cell count (1–20 million); stack transactions are capped at 100,000. `--test` runs built-in correctness checks without the benchmarks. `--run` uses the compiled backend; `--interpret` uses the retained tree interpreter as a reference (the controller still prepares compiled rules at load time).

## Rule language

```text
rule Add(Zero, $b) => $b
rule Add(S($a), $b) => S(Add($a, $b))
run Add(S(S(Zero)), S(Zero))
```

Result: `S(S(S(Zero)))`.

- Symbols are case-sensitive; identifiers contain letters, digits, underscores, or dots.
- Variables begin with `$` and are local to their rule. Repeated variables require structural equality; RHS variables must be bound on the LHS.
- Rules are ordered; the first matching rule wins. No matches at the root cause a left-to-right recursive search for nested rewrites.
- `step TERM` evaluates one rewrite; `run TERM` normalizes until no more matches, subject to a budget.
- One command per line; comments begin with `#`.

### Addressed system state (new in v0.2)

```text
rule World(Packet($data), $inbox) => World(Empty, Cons($data, $inbox))
slot network = Packet(Hello)
slot storage = Nil
exchange network storage
show network
show storage
collect
```

Result: `committed`, `Empty`, `Cons(Hello, Nil)`, then collection statistics.

| Command | Semantics |
|---|---|
| `slot NAME = TERM` | Create or replace persistent named state |
| `show NAME` | Print named state |
| `apply NAME` | Apply at most one root-level rule to the named slot and print it |
| `reduce NAME` | Normalize the named slot (including nested terms), then print it |
| `exchange A B` | Evaluate a root-level rule on `World(A-state,B-state)`; commit both replacements if valid |
| `collect` | Reclaim unreachable non-atom nodes, keeping all named slots and their descendants |

An exchange with no match leaves both slots unchanged; a result without exactly two World children is rejected before either slot changes. The two slots must be distinct. This is logical atomicity in a single-threaded controller, not a filesystem or network transaction. Slot names are explicit addresses; unrelated slots are not traversed. The previous `run World(...)` form remains compatible.

## New in v0.2

### General rule compiler (register IR, not machine code)

Each supported rule is compiled on registration; no finite-domain enumeration is required. The rule compiler emits:
- **Test**: check a node's tag and arity, then bind its child handles to registers.
- **Equal**: enforce equality between registers representing repeated source variables.
- **Build**: construct replacement nodes in postorder from registers. Constant atoms are interned once at compilation.
- **Result register**: return the completed replacement; captured subtrees are reused without copying.

EXA's public instruction remains the transformation rule. These internal operations are implementation details, not a new public arithmetic ISA. A bounded reusable scratch register array avoids per-rule heap allocation. The interpreter remains a reference backend. This is a general bytecode compiler for the supported term language, not a general native JIT; arbitrary loops still execute via repeated transformations.

### Indexed dispatch

Rules are indexed by root symbol and arity. Variable-root rules are merged with matching indexed rules in original order. A bounded 64-entry direct-mapped shape cache further filters literal immediate-child patterns for root buckets of 3–64 rules without wildcard roots. It checks the entire signature to handle hash collisions and invalidates when rules are added. Deep matching and repeated-variable equality still run. The cache retains candidate IDs, not node handles, so collection cannot invalidate it.

### Reusable structural memory

Nodes are 24 bytes on the measured platform, storing a symbol, arity and four child handles. The mark/sweep collector traces named roots and interned atoms and reuses freed slots. It does not move live nodes, and it retains arena capacity for reuse. Collection is explicit at safe points; the stack benchmark invokes it every 1,024 transactions. Interned symbols/atoms are not reclaimed. The C++ API must provide every externally held root when collecting; stale IDs are invalid and can alias reused storage. The CLI exposes no raw handles.

### Turing-machine compatibility and finite specialization

The prior tape encoder and three-bit truth-table specializer remain. The encoder represents head movement and unbounded tape growth in terms; the implementation has finite memory, depth and execution budgets. Finite specialization is separate from the new compiler and only suitable for small finite domains.

## Validation

The built-in suite includes previous tests plus 2,000 generated compiled/interpreted comparisons, repeated-variable structural equality, rule order and wildcard precedence, deep matching with cached shapes, cache invalidation, nested reductions, incremental rule loading, named-slot isolation, invalid exchange rollback, garbage collection and slot reuse. The benchmark additionally checks all eight truth-table outputs. Both backends are run on the example file.

`RESULTS.txt` records a real GCC 14.2 hosted Linux run. `RESULTS_v0.1.txt` preserves the earlier measurements.

- **Rule 110:** same one million pseudorandom packed inputs, prebuilt symbolic roots, seven measured runs after warmup. Separately records rule loading/compilation and finite specialization. Native direct logic and packed lookup are strong baselines.
- **Stateful stack:** bounded-depth deterministic binary push/pop sequence, with 32 unrelated and three relevant rules. A rolling checksum incorporates each returned value plus final stack contents. Timing includes construction and periodic collection; fresh setup per run is separate. Native C++ vector stack is the optimized direct baseline. Both EXA backends use the same arena/GC; the no-GC row isolates the memory-reuse effect. Reported node slot storage is allocated logical slots times sizeof(Node), not process RSS, vector capacity, or total memory.

The reference interpreter shares v0.2's arena implementation; it is not a byte-for-byte v0.1 executable. The timings measure hosted software, not CPU vs EXA silicon. No claim of universal performance superiority is made.

## Limits and next milestones

This is single-threaded and intended for trusted rule files only, not a security sandbox. Limits include four children per node, 16 variables per rule, 1,024 compiler registers, 64-level rule depth, 512-level traversal depth, one million allocated arena slots, and a 1,000-step normalization budget. The build has no I/O devices, hardware backend, general native-code generator, automatic rule fusion, or parallel fabric. The collector retains memory capacity and interned atoms. Explicit collection is required in long-running slot programs. The compiler scratch and shape cache are single-controller state, not thread safe.

Next: general native code lowering, safe fusion of chains with explicit observability semantics, more representative stateful workloads, memory and energy measurement, then a hardware feasibility experiment. Native baselines remain substantially faster in these workloads; advancing beyond them is a separate research goal.

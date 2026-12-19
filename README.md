# EXA 0.1 — Exchange Architecture prototype

This is a CPU-hosted C++17 implementation of the EXA computational model, not a hardware CPU or a new instruction set fabricated in silicon. It has no external libraries. The single controller recognizes and replaces immutable symbolic structures with user-defined rules.

## Build and run

On Windows with Visual Studio Build Tools (C++ workload) and CMake, open a Developer PowerShell in this directory:

```powershell
cmake -S . -B build
cmake --build build --config Release
.\build\Release\exa.exe
.\build\Release\exa.exe --run examples.exa
ctest --test-dir build -C Release --output-on-failure
```

With GCC or Clang on Linux/macOS (or MinGW on Windows):

```sh
g++ -std=c++17 -O3 -Wall -Wextra -Wpedantic main.cpp -o exa
./exa
./exa --test
./exa --run examples.exa
./exa 5000000
```

The numeric argument controls the number of benchmark inputs (1–20 million). No argument runs the tests and a 1 million input benchmark. `--test` skips benchmarks. `--run` loads arbitrary symbolic rules from a text file, sequentially.

## Rule language

```
rule Add(Zero, $b) => $b
rule Add(S($a), $b) => S(Add($a, $b))
run Add(S(S(Zero)), S(Zero))
```

Result: `S(S(S(Zero)))`.

Symbols are case-sensitive names consisting of letters, numbers, underscores and dots. A symbol without arguments is an atom; variables begin with `$` and are local to a rule. Repeated variables test structural equality; all replacement variables must be bound in the pattern. The controller selects the first matching rule at the root, then recursively searches children left-to-right when necessary. `step` executes one such transformation; `run` repeats until no rule applies, subject to a budget. Comments start with `#`.

There are no instruction-specific arithmetic, branch, or jump operations in this rule language. A cross-system exchange can represent an atomic update through a single immutable root:

```
rule World(Packet($data), $inbox) => World(Empty, Cons($data, $inbox))
run World(Packet(Hello), Nil)
```

Result: `World(Empty, Cons(Hello, Nil))`. The old root is unchanged. This is atomic at the logical single-threaded state level, not a network or filesystem transaction.

## Architecture

- **Arena:** 32-bit node handles; immutable nodes contain an interned symbol and up to four child handles. Shared children are referenced rather than copied. Atoms are interned.
- **Interpreter:** validates rules, matches patterns against terms, binds variables and constructs replacement terms. A complete root is published only after construction succeeds. Ordered rules ensure deterministic selection.
- **Turing machine encoder:** compiles left, right and stationary transitions into rules. Lists on both sides of the head extend with blank symbols as needed. The example increments binary 1011 to 1100. This constructs a universal computational model in principle given unbounded storage; the actual prototype has finite limits.
- **Specializer:** for a three-bit input and one-bit output, evaluates the source rules for all eight combinations, then packs the outputs into an 8-bit truth table. Evaluating an input is a bit lookup. It is a deliberately narrow example of eliminating dispatch and matching, not a general JIT or hardware synthesis engine. This specializer is available through the C++ API and demonstrated by the benchmark; the text loader itself uses the generic interpreter.

## Tests and benchmark

`RESULTS.txt` records one actual test and benchmark run in a hosted Linux environment with GCC 14.2. The correctness tests cover arithmetic, repeated variables, invalid replacement rules, cross-system replacement, Turing-machine head movements and tape extension, a nontermination budget, and all packed kernel inputs. The sample text program was also executed.

The benchmark computes one million independent elementary cellular automaton Rule 110 transitions on a deterministic pseudorandom sequence of 3-bit neighborhoods. It uses the same inputs and checksum for all implementations, including optimized native logic and a native lookup baseline. Input generation and preparation of the eight symbolic roots are outside timed execution; specialization time is printed separately. Results are seven timed runs after warmup, with alternating execution order. This is a narrowly scoped microbenchmark, not a full cellular automaton simulation or chip performance comparison. The generic path uses prebuilt input terms, while specialized and native paths consume packed inputs directly. No allocation-intensive workload is measured. The native logic baseline is intentionally not weakened.

## Limits and next milestone

This is an experimental, single-threaded implementation. It is not an untrusted-code sandbox; only run trusted rule files. The arena has no garbage collection and retains prior nodes; a one-million-node limit, 16 variables per rule, four children per node, 64-level parser depth, 512-level traversal depth and 1,000-step normalization budget keep the demos bounded (these do not guarantee safety for all adversarial inputs). The parser is line-based. Multi-system state is modeled structurally, not physically separate banked hardware. No real I/O, parallel fabric, OS integration, arbitrary rule compiler, FPGA or power measurement is included. Windows build instructions are supplied but not executed here.

Next: add focused slot addressing, indexed rule dispatch and reusable arena storage, then implement general rule compilation with a matched native baseline. Benchmark larger stateful workloads and memory cost before considering FPGA RTL. Go/no-go: preserve the interpreter's semantics on differential tests, demonstrate lower end-to-end latency or memory traffic on a representative workload against optimized native code, and account for compilation/setup and storage costs. A speedup over the interpreter alone is not evidence of an advantage over a CPU.

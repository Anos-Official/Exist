# EXA 1.0 performance release

The public structural instruction model, rule order, logical step/visit budgets,
and existing commands are unchanged. This release is a software optimization,
not a replacement physical CPU.

## Internal optimizations

- Exact per-comparison DAG memoization avoids exponential repeated traversal of
  shared immutable descendants. Memo entries include the comparison height to
  preserve the original equality depth limit. Each comparison starts a fresh
  epoch; there is no dependence on unreclaimed or recycled arena handles.
- Ordered literal-path discrimination builds bounded dispatch plans for large
  rule buckets. A path can extend up to four levels. Unconstrained and equality
  rules stay in the fallback candidate list, and remaining guards still run.
  Rule registration clears plans; batch execution groups by the selected
  candidate list, including separate native code for independent groups.
- Proven constant results are cached by exact root handle in the adaptive and
  native automatic dispatch paths, invalidated on collection or rule changes.
  Arbitrary rewrites and dynamically constructed results are not cached.
- Dense atom/scalar metadata removes hashing from common allocation paths;
  interpreter replacement uses fixed-size storage, and collection reuses mark
  workspaces. Minor GC avoids queuing mature nodes unnecessarily.
- Batch publication skips local-reference remapping for tiles that produced no
  nodes. Persistent lanes acquire bounded chunks of work to reduce contention.
- SIMD floating-point kernels dispatch the operation outside their inner loops.
  Integer Fields decode arithmetic operators once and retain checked arithmetic.
- Windows compatibility: rename a test variable that collided with the Windows
  SDK's `small` macro. This fixes the compile failure shown in the user's log;
  full MSVC runtime validation still requires a fresh Windows build.

## Correctness

The old regression suite remains enabled. New regressions cover memoized
equality, depth exhaustion, recycled handles, literal-path priority, intermediate
guards, batch/backend equivalence and plan invalidation. One existing batch test
now expects two native groups and 9,000 native calls rather than four chunks and
21,000 calls: the result/ordering checks are unchanged.

See RESULTS.txt for raw benchmark output. Benchmarks depend on host, CPU,
compiler, and input structure. Native and interpreter results should not be
compared to a different machine's C++ baseline.

## Measured comparison

On the same Linux x64 host with GCC C++17 -O3 and seven timed runs,
the final release build passed 238 regression checks, 50 integration checks,
and all 37 CMake-declared test commands (run directly because CMake was not
installed on this host). The immediately preceding optimization build also
passed 238 checks using the simulated Win64 JIT calling convention and 230
with native code disabled. Native Windows/MSVC compilation and execution remain
to be verified on a Windows machine.

The raw same-host baseline is in RESULTS_v1.0_baseline.txt, and
RESULTS_v1.0_comparison.txt lists every comparable median, including
regressions. Large gains are workload-specific: the DAG comparison uses
repeatedly shared subgraphs, and the large batch uses 64 ordered deep rules.
Small dispatches, projected stack operation and already-fused work are broadly
similar; some parallel or small workloads regress, so this is not a universal
speedup. The isolated million-double Field benchmark is memory-bandwidth
dominated and showed no consistent speedup; it is included for transparency.

To reproduce the isolated Field measurement:
```sh
g++ -std=c++17 -O3 perf10_field_bench.cpp -o fieldbench
./fieldbench
```

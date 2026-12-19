# EXA v0.8 — adaptive controller

> For current syntax and semantics, use the [complete EXA 1.4.1 language reference](LANGUAGE.md). This feature note provides background; the complete reference takes precedence if details differ.

`--run file.exa` and `--adaptive file.exa` select the adaptive controller.
`--native`, `--bytecode`, and `--interpret` preserve explicit policy overrides.
`workers N` sets the maximum lane count (1–8), not a requirement to use
all lanes on every operation. The default remains two lanes.
`policy` displays cumulative strategy selections, observations and
exploratory decisions; `policyreset` forgets profiles and counters (not
already generated code).

## Three levels of selection

1. **Rule-proven execution:** Root shape dispatch can prove an atom or
   direct capture result without executing a rule. Safe terminating
   atom chains fuse only in normalization, retaining their logical
   rewrite count. Repeated-variable tests, wildcard ordering and deep
   pattern checks remain intact.
2. **Scalar tiering:** Cold tiny rule sets can use the interpreter;
   indexed bytecode handles ordinary cold rewrites. Rule IR test and
   build counts estimate work, with an extra weight for structural
   equality. A root shape must repeat before native promotion (16 calls
   for higher estimated cost, 64 for lower cost; trivial work stays
   bytecode). Generated code still respects the existing JIT cap.
   Projected rewrites similarly tier bytecode/native. These fast-path
   decisions use hotness and static cost, not per-call wall-clock timing.
3. **Measured workload selection:** Batch, Strand and Depth profiles
   use eligible strategy masks, work estimates, lane count and
   logarithmic size classes. The first choice is a conservative cost
   heuristic. Later invocations select the lowest measured time per
   logical unit, occasionally explore unmeasured permitted modes,
   and refresh a less-sampled mode every 16 invocations. EWMA smooths
   timing noise; cold JIT cost is included and decays on later samples.
   There is no duplicate execution solely for profiling.

Batch decides after exact-handle deduplication, so a million repeated
handles do not incorrectly imply a million expensive transformations.
Large independent workloads can use portable or native tiles at 1/2/4/8
lanes within the worker limit. Tiny eligible Strand prefixes use ordinary
serial turns unless estimated work warrants a barrier. Larger prefixes
can use serial, parallel bytecode or native plans. Structural Depth
uses at most 64 read-only lookahead occurrences to avoid dispatching
small/early-goal searches; generative Depth uses budget and levels.
Eligible Depth searches can use serial or 2/4 lanes.

The lane pool supports bounded active subsets; idle lanes do not enter
the selected barrier. Native chunk compilation uses the available
pool when installing code, separately from the chosen execution width.
All measured strategies execute real requested operations, so exploration
can temporarily choose a slower strategy. Timings affect performance,
not observable structural results or the deterministic logical clock.
No worker measures or mutates controller policy.

## Bounded state and transparency

There are 128 direct-mapped profiles per operation family (six families),
allocated only when needed. Collisions discard the old profile. Rule
registration invalidates all profiles, while code caches already use rule
revision invalidation. The profile key includes relevant shape, workload
class (including total and unique batch size) and lane cap; it does not retain arena handles and survives GC.
Strategy counters describe chosen paths, not guaranteed native machine-code
calls: denied executable memory or exhausted code budgets fall back to
portable execution. Existing actual native-call counters remain available.

The measured policy uses timed execution after common eligibility,
deduplication or lookahead work, normalized by logical work count.
It is a lightweight online heuristic, not a guaranteed globally optimal
scheduler. Host timing noise, distribution shifts, allocation overhead,
profile collisions and exploration affect performance. It does not
change the independent rule semantics, first-match order, batch publication,
Depth visit/level limits or Frontier conflict rules.

```
workers 4
rule Identity($x) => $x
step Identity(A)
batchrepeat many = 100000 Identity(Value)
batchapply many
policy
```

Run `exa --run adaptive.exa` for the new controller and
`exa --native adaptive.exa` to bypass the new policy. The default
benchmark includes trained adaptive-vs-forced execution on expensive and
cheap batches, tiny Strand waves, small Depth searches and scalar captures.

## Measured results

Hosted Linux x86-64, GCC 14.2, seven-run medians in ms. Batch tests
have 16 real learning rounds followed by seven timed invocations.

| Workload | Forced native | Adaptive |
|---|---:|---:|
| 100,000 distinct items, 64 rules | 4.416 | 4.445 |
| 100,000 distinct capture-only items | 1.684 | 1.229 |
| 512 two-item cheap Strand waves | 13.691 | 0.099 |
| 512 small Depth searches, 3 visits | 14.466 | 0.029 |
| 100,000 scalar captures | 1.569 | 1.089 |

The expensive batch converged to four native lanes; the light batch to
one native lane. The two small-workload tests intentionally compare forced
thread barriers with the policy's serial choice, not a claim of universal
compute speedup. Exploration costs are excluded from the timed batch
medians, but the chosen strategies and observed costs include those real
learning invocations. See RESULTS.txt for timing ranges and counters.

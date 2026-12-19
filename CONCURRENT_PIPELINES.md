# EXA 1.3 — Cooperative Modifier teams and concurrent pipelines

> For current syntax and semantics, use the [complete EXA 1.4.1 language reference](LANGUAGE.md). This feature note provides background; the complete reference takes precedence if details differ.

## Use

A normal `pipeline SOURCE into DEST` automatically uses a team of
Workers when the workload and selected backend justify parallel execution.
The same team mechanism applies to explicit batch Worker jobs and
batch-processing Director events.

Submit multiple independent pipelines to execute together:

```exa
pipelinequeue a from batchA into resultA
pipelinequeue b from batchB into resultB
pipelinejobs
pipelinepump 2
```

`pipelinepump` without a number uses a budget of 256 jobs.
A pump runs one wave, with at most 1,000,000 input occurrences; additional
jobs remain pending. Up to 256 jobs and 2,000,000 input occurrences can
be retained in the queue. Names and pending destinations must be unique.
Cancellation removes a pending job and releases its input reference.

The sample `modifier_concurrent.exa` creates independent structural work,
queues two pipelines, and asserts the outputs. `modstats` shows
`shared_tiles`, `shared_items`, `team_runs`, `team_peak`,
`waves`, `pipeline_peak`, and pending jobs.

## Execution and performance

- Each participating physical lane selects a distinct logical Worker
  and uses private registers and staged construction storage.
  The selected leader supplies shared compiled dispatch plans; the
  same native machine-code functions are callable by separate lanes.
- The controller reuses the persistent Frontier lane pool and does
  not create an OS thread per pipeline or per Modifier.
- Independent uncached pipelines are striped into one batch wave.
  Exact input handles are deduplicated across the wave, preserving
  per-pipeline output order. Identical full input sequences also
  share a result snapshot, with pointer identity or exact handle
  equality confirmation.
- The adaptive policy continues selecting serial, bytecode, native,
  and parallel strategies. Cheap jobs or repeated uniform handles
  may use fewer Workers; the broadcast optimization remains active.
- Banker probes run before computation. One remaining uncached
  input can use the previous allocation-free memo discipline.
  Multi-input waves intentionally do not create per-input memo
  entries because match statistics are wave-wide.
- Large independent result slices are scattered on the shared
  lanes; Porter publishes all validated outputs at the controller
  barrier. Bankers and Directors manage metadata on the controller.

## Semantics

A queued job captures its input snapshot at submission, even if its
source batch is later changed or deleted. Pending inputs are GC roots.
Rules are evaluated as of the pump. Dependent pipelines must be
submitted after their prerequisite result has been published.

Each successful wave publishes destinations in submission order.
Before work, output capacity is checked. Before publication, all
destination handles and budgets are validated. If computation or
validation fails, no destination is published and the queued jobs
remain pending. Unreachable temporary arena construction may remain
until collection, as with existing batch failures. Cancel a faulty job
to retry the others. The entire queue is not one transaction across
multiple waves.

`batchstats` after a wave describes actual uncached work. Shared
inputs may reduce its item count, and a fully cached wave reports zero
executed items. `modstats` tracks logical pipeline completions, cache
hits and actual participating lane agents separately.

Concurrency happens during a pump, not in background threads between
instructions. Normal controller instructions, external host calls,
intrinsic evaluation and interpreted fallback remain serialized when
required. Routing and state publication are controller-authoritative.

## Measured validation

Release GCC x64 build, seven runs, same host: two independent 50,000-item
batch snapshots with identical handle sequences and 64 ordered rules.
Sequential pipelines took a median of 3.839 ms; a concurrent wave took
1.985 ms (1.93x faster). This measures the shared-input fast path, not a
universal multi-core speedup. Distinct-input concurrency is separately
covered by regression tests and the four-Worker example.

292 native, 292 simulated Win64 calling-convention, 284 portable regression
checks, 50 integration checks, 51 language checks and all 40 CMake-declared
test commands passed. CMake itself was not installed on the validation host,
so its declared commands were executed directly. Actual Windows/MSVC and
GPU performance remain unverified.

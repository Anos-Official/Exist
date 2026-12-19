# EXA 1.3 — Modifiers

> For current syntax and semantics, use the [complete EXA 1.4.1 language reference](LANGUAGE.md). This feature note provides background; the complete reference takes precedence if details differ.
The adaptive controller can provision four local specialized execution units.
They are not external adapters, do not require host capabilities, and cannot
publish outside the controller's existing slot/batch/data boundaries.
Each role has a controller-managed pool of up to eight instances. Provisioning is based on workload size and event backlog; the worker limit caps the desired pool width. Units are retired after 16 inactive instructions or explicitly with modtrim. Named Banker data migrates to retained storage, and active Director queues/routes survive trimming. Per-agent work is delegated across jobs while lane-level parallelism remains bounded by the shared worker pool.

| Modifier | Specialization |
|---|---|
| Worker | Bulk independent rewrites, adaptive parallel/native batch dispatch, uniform-handle broadcast, tiled checked integer and SIMD floating Fields |
| Banker | Named immutable snapshots and bounded weak exact-input transformation memo |
| Porter | Transfer term handles, share immutable batch storage and typed value references, publish via normal destinations |
| Director | Bounded FIFO event routing, forwarding and explicit delivery budgets |

Automatic delegation is enabled for the adaptive backend by default:
* batchapply of at least 256 items uses all four roles through a coordinated pipeline; nonuniform batches use the
  existing native/bytecode adaptive engine and lane pool. Uniform repeated
  exact handles use one pure rewrite and a contiguous broadcast.
* fieldmap/fieldzip/floatmap/floatzip of at least 4096 cells use Worker and the
  existing numeric kernels and shared lanes.
* datacopy uses Porter.
* Explicit storage, memo and routing requests provision Banker and Director
  only when needed. No speculative memoization of ordinary scalar rewrites.

`modifiers off` turns off automatic delegation; explicit requests still work.
Explicit backends preserve their selection and do not automatically delegate.
Statistics describe actual routed jobs and transfers, not hypothetical work.

## Packets and ownership

Packets are immutable and carry a term handle, batch snapshot or typed data
reference. Batches use copy-on-write storage: appending detaches only when
shared. Porter copies references rather than payloads; publication still checks
destination budgets, versions, handle validity and normal change notifications.
A batch verified in the current arena GC epoch can be published without scanning handles again; new or stale snapshots are revalidated. Typed aliases already held in the same DataBank do not rescan the storage budget. Other publications may cost time proportional to metadata or handle count. Staging or validation does not copy the underlying payload.

Banker retains named packet references and participates in GC root discovery.
Its 4,096-entry direct-mapped transformation memo is weak and invalidates on
every arena collection and rule registration; intrinsic evaluation bypasses it.
Memo requests explicitly permit reusing immutable result identity.
Banker holds at most 4,096 named keys and 64 MiB of logical packet payload;
shared payloads are physically shared but conservatively counted per key.
Structural graph memory is controlled by the arena's node budget.

Director holds at most 4,096 routes and 4,096 queued events, with a 64 MiB
logical payload budget. Each delivery is one logical routing step. Forwarded
events move to the FIFO tail without copying payloads. Cyclic routes yield when
the pump budget is exhausted. Destination lookup and Worker computation faults
do not consume the event; callers can reroute or cancel the head. Each successful
hop commits its own publication; the entire pipeline is not a transaction.
Workers never independently publish state; their output is passed to the
controller for validated publication.

## Syntax

```text
modifiers on
modstats
modtrim
pipeline SOURCE into DEST
pipelinequeue NAME from SOURCE into DEST
pipelinepump [MAX_JOBS]
pipelinejobs
pipelinecancel NAME
modstore KEY = Term(A)
modstore KEY slot SLOT
modstore KEY batch BATCH
modstore KEY data DATA
modload KEY into DEST
moddrop KEY
modmemo SLOT into DEST
modcopy slot SLOT into DEST
modcopy batch BATCH into DEST
modcopy data DATA into DEST
modwork batch BATCH into DEST
modwork slot SLOT into DEST

modroute TOPIC to worker NEXT_TOPIC
modroute TOPIC to banker KEY [then NEXT_TOPIC]
modroute TOPIC to porter DEST [then NEXT_TOPIC]
modroute TOPIC to director NEXT_TOPIC
modemit TOPIC = Term(A)
modemit TOPIC slot SLOT
modemit TOPIC batch BATCH
modemit TOPIC data DATA
modpump BUDGET
modcancel
```

Director Worker routes accept structural terms and batches, not arbitrary typed
data; numeric Fields use the dedicated checked Field commands. A route may
target a not-yet-defined event, but delivery rejects until it is configured.
Porter selects the correct destination namespace from packet type. Publishing a
term to a slot automatically uses normal Frontier slot notifications.

Run `exa --run modifiers.exa` for a complete routed pipeline.

This is a software architecture on the existing CPU. Worker is GPU-like in its
bulk workload specialization, not a physical GPU or an independent universal
processor. Actual native/GPU adapters are unaffected.

## Validation and measurements

Linux x64 GCC C++17: 266 release regression checks, 258 native-disabled
checks, 266 simulated Win64 ABI checks, 50 integration checks, 38 CMake-declared
test commands (run directly), and the Modifier pipeline on all four backends.
Native Windows/MSVC remains to be verified on Windows.

Seven-run median on the release build:
* 100,000 identical handles with 200,000 unrelated arena nodes: generic batch
  0.352 ms, Worker broadcast 0.029 ms (about 12.1x). This is a specific
  repeated-handle workload, not a universal Worker speedup.
* 1 MB immutable typed buffer: explicit deep copy 0.060 ms, Porter reference
  share below the benchmark's 0.001 ms display precision. This compares copying
  bytes to aliasing an immutable value, not physical memory bandwidth.

Raw output is retained in RESULTS.txt and RESULTS_v1.1_*.txt.

## Automatic pipeline in 1.2

Director selects a route, Banker checks a bounded exact-snapshot memo,
Worker executes when necessary, and Porter publishes the result. Only
observed allocation-free rewrites are automatically memoized; intrinsic
evaluation bypasses the memo. Results are invalidated on rule registration
or collection. These automatic memos do not root term graphs. Each bank
keeps at most one automatic batch entry; named storage retains the previous
global budget. `pipeline` explicitly requests this route even for a small
batch; the adaptive backend alone enables automatic reuse. Large numeric
Field instructions still use their specialized Worker path, while pure
copies use Porter without unnecessary computation.

Instances are distinct execution sessions, not new OS threads. A large batch can be worked on by several Worker sessions simultaneously, sharing the selected dispatch plan and persistent parallel lanes. Independent job submissions can also share a concurrent wave. See [CONCURRENT_PIPELINES.md](CONCURRENT_PIPELINES.md).
Directors preserve a shared FIFO ordering for explicit events.

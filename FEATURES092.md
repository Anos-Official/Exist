# EXA 0.9.2 — feature-release finish

> For current syntax and semantics, use the [complete EXA 1.4.1 language reference](LANGUAGE.md). This feature note provides background; the complete reference takes precedence if details differ.

This release expands the remaining areas of FEATURES091.md. All ordinary
controller features remain backward compatible by default. Optional paths
are explicit where they change resource behavior. This is a software research
prototype, not a physical CPU or a production isolation boundary.

## Controller and compilation

- `recordtraces on`: after observing an exact bounded structural input,
  record up to 16 actual logical rewrites, compile the full input/output as
  a guarded rule, and reuse on subsequent exact matching inputs. This
  captures data-dependent branches and loop segments, including wildcard
  rules, without assuming termination. The guard and revision protect
  against stale or different inputs. Larger/ambiguous traces use the normal
  engine. This is exact-value specialization, not an unrestricted symbolic
  tracing optimizer. Intrinsics disable this cache.
- `autobatch on`: consecutive independent `apply SLOT` commands in the same
  file are planned together (up to 64), with separate ordered publication
  and output; duplicate slots, other commands and unsupported backends end
  the group. `batchchain SRC DST ROUNDS` fuses root rewrites in bounded
  private overlays and imports final reachable results only.
- `rule Choice($x) when $x is A => Selected` adds ground structural guards;
  multiple equality/ground constraints lower to a single guarded pattern.
- `I64.-42`, `F64.2.5`, `B1.true` are unboxed native leaves: canonical
  symbols preserve literal matching, while their native bits occupy the
  existing node payload (no extra child record). `intrinsics on` enables
  arithmetic, comparisons and bool operations using those bits. Legacy
  wrapped Int, Float and Bool remain available. Canonical numeric symbols
  still occupy symbol-table entries; the arena is not a tag-free value VM.
- AVX2 float Field paths are enabled in AVX2-targeted builds, SSE2 on x64
  and NEON on AArch64; all have a scalar tail/fallback. AVX2 is a build-time
  target, not forced on older processors.
- `datalimit BYTES` applies an aggregate data-bank payload limit counting
  shared records/arrays once; `regionlimit NAME ROOT_COUNT` bounds named
  region roots. Existing arena, task, batch, I/O and search limits remain.
  These are logical budgets, not a limit on process RSS or foreign code.
  Regions are named lifetime groups, not physically separate heaps.

## Frontier and Depth

- `threadtransaction NAME = TERM on SLOT,...` runs wide transaction
  projections in parallel, with the same ordered commit and optional
  version-checked speculation as compact Strands. Up to 1,024 slots.
- Priority waves may speculate across mixed priority tasks; before every
  ordered commit the ready queue is recalculated. Any change in serial
  priority order stops the wave, discarding unused proposals. LanePool's
  dynamic job assignment balances eligible work. Hard real-time scheduling
  is not provided.
- Resumable BFS, DFS and priority search preview independent frontier
  occurrences in parallel and consume them only in the reference order.
  `searchrebase SESSION TERM` resets traversal while retaining bounded
  memoized match/prune/expansion results for shared immutable handles;
  rule revisions discard stale memo entries.
- `search NAME = TERM until PATTERN constraint` also requires the
  user-defined `Check(candidate) => True` predicate. This supports
  rule-defined constraint problems; there is no general-purpose SMT solver.

## Native, offline and GPU

- ARM64 AAPCS64/Windows ARM64 JIT generation is included, using validated
  direct helper calls, preserved nonvolatile context register, W^X code
  pages and instruction-cache flushing. The generated instruction subset
  is exercised by a deterministic host-side simulator with direct,
  repeated-equality and projected group cases. Actual ARM64 OS execution
  is not available on this test host.
- Native C++ AOT and wasm32 rule exports support typed arithmetic via
  specialized C++ helpers or the WASM arena host. The JS float formatting
  can differ from C++ for some decimal/exponent representations. The
  standalone C++ and WASM exports are rule programs, not every controller
  service. A full-controller Emscripten CMake build path is provided:
  `emcmake cmake -S . -B build-wasm -DEXA_ENABLE_NATIVE=OFF`,
  then `cmake --build build-wasm`. Requires an installed Emscripten
  toolchain and a runtime supporting pthreads/SharedArrayBuffer; not
  cross-built or run here.
- `emitgpurules "rules.wgsl"`, `gpuarena "arena.bin"`, `gpuroot SLOT`
  export bounded arbitrary structural rule passes (source priority, deep
  tests, repeated equality, staged construction). Use
  `exaGPURules(device, shader, nodes, roots, stride)` in gpu_host.js.
  The immutable arena is five uint32 words per node, and stride is declared
  in the shader. Result rows: status, result handle, staged count,
  staged five-word nodes. Local handles have bit 31 set. Status 2 indicates
  a bounded equality/validation fallback; the caller must resolve staged
  handles or use CPU fallback. Snapshot and shader must belong to the same
  rule/arena layout. GPU arithmetic and structural shaders were generated
  but no GPU runtime is available to verify dispatch here.

## Host interfaces and replay

- `--allow-tcp ADDRESS PORT` extends the explicit host capability to a
  numeric IPv4 endpoint; script code cannot select arbitrary addresses.
  `--allow-loopback PORT` remains. This is bounded raw TCP, not TLS/HTTP.
- `wav SRC DST RATE CHANNELS` encodes little-endian PCM16 audio and
  `ppm SRC DST WIDTH HEIGHT` encodes RGB8 frames. They can be written
  asynchronously or passed to a trusted adapter. device_host.js includes
  real browser WebAudio and Canvas bridges for explicitly supplied devices;
  actual hardware playback/display is not tested here.
- `sandboxrun "rules.exi" TERM into SLOT` executes a verified rule image
  in a separate pure-rule engine with restricted node/rewrite/depth budgets.
  No host capabilities or rule installation escape that engine.
  Native shared libraries are still trusted in-process code, not sandboxed.
  `sandbox_wasm.js` provides foreign i64-to-i64 WASM adapters in timed work-
  ers with no imports, memory, tables or start function. Both a successful
  transform and a nonterminating transform deadline are tested.
- `taperecord`, `tapesave "file"`, `tapeload "file"`, `tapeverify`,
  `tapestop`: record/replay clocks, async submissions and observed results,
  and verify controller pump turns/ticks. Replay suppresses asynchronous
  submissions and returns captured buffers. Input fingerprints and event
  order are checked. Direct synchronous file/device operations are not
  intercepted; failed host calls and thread interleavings aren't replayed.
  Existing publication journals cover slot commits.

## Inspection

Open visualizer.html locally, then choose a DOT file from `frontierdot` to
filter tasks and highlight dependencies. IR disassembly remains available.
For actual emitted native machine instructions, capture `tracecode` hex
output and use `python native_disasm.py HEX_FILE` with GNU objdump (ARM64
requires an ARM64-capable objdump). Module visibility remains lexical;
imports are trusted and not a fully linked package system.

## Test and release scope

`exa --test` covers the new features and the legacy regression suite.
`integration092.py ./exa` runs prior integration checks and new CLI,
offline typed native/WASM, sandbox/replay and GPU-export checks.
The release includes hardware-independent implementations across the
remaining categories. Hardware/device/ARM64/Emscripten execution, full
foreign-native isolation, unrestricted trace specialization, separate
physical heaps, full deterministic replay of synchronous external effects
and comprehensive package linkage remain outside the verified scope.
These are not silently marked complete. The next performance release can
target the stable tested scope without needing to add more features.

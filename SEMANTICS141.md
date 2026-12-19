# EXA 1.4.1 — semantic corrections

The authoritative syntax and behavioral contracts are in [LANGUAGE.md](LANGUAGE.md).
This release note records the changes found during the reference audit.

| Prior limitation | Correction |
| --- | --- |
| Flow cache keyed only by rule revision and input handles | Also keyed by intrinsic mode |
| Search and journal reuse across intrinsic-mode changes | Invalidate/rebase search results; reject incompatible journal replay |
| Rule images omitted intrinsic mode | EXA-IR-2 records mode; sandbox respects it; EXA-IR-1 remains readable |
| Sandbox input could not reference a slot | Accepts ground VALUE, including @slot |
| DataBank bridge converted values to display strings | Explicit typed round-trip via datatoslot/slottodata, including text and buffers |
| Float display rounded small numbers to zero | Full round-trip precision |
| Float lexer relied on platform-specific stod behavior | Decimal/scientific parser accepts representable subnormals and rejects malformed/overflow/underflow-to-zero literals |
| Offline packed literal handling differed | C++ and WASM term runners canonicalize packed atoms and reject children |
| Rewrite budget required an extra charged no-match probe | Counts successful rewrites; zero is valid for an existing normal form |
| Float Fields lacked integer Field counterparts | Added floatget, floatset, floatregion, floatstencil, floatmatmul, floatconvolve |
| DataBank lacked comparisons | Numeric comparison set and equality/inequality for bool and string |
| Module scoping broke Check/True/False protocol | Global protocol tags; module global exits module scope |
| Rank/Check only accepted plain atoms | Packed Rank and typed Boolean Check, normalized results in intrinsic mode |
| Fold could accumulate unresolved arithmetic | Optional resolved mode normalizes the seed and each accumulator |
| Task Gate directive invalid; delay accepted only a plain atom | Gate selects a directive; After also accepts I64 |
| Unsigned arguments accepted negative-zero spellings | Explicit decimal-only unsigned validation |

## Migration notes

- datatoslot is deliberately corrected: integer data now produces I64.N,
  not a raw numeric atom. String data produces Text.HEX, buffer Bytes.HEX.
  Use slottodata to reverse it. Floats retain their finite numerical value;
  packed zero is canonical, not a bitwise-preserving negative-zero encoding.
- datashow float formatting can change (e.g. 8.000000 becomes 8).
- A literal rewrite budget now permits exactly that many rewrites.
- Check, True, False are global protocol tags; qualify a custom module tag
  explicitly if needed. module global reserves that module name.
- Root-only execution remains root-only; use resolve/run/reduce or
  fold ... resolved when evaluation is required.

## Deliberate boundaries

The audit did not turn structural rule execution into a conventional
imperative language. Generic Worker packets still require a term or batch;
DataBank Field work has explicit operation commands. No implicit shifts
between typed representations, unbounded loops, automatic global rollback,
arbitrary C library isolation, or unrestricted device access were added.
Offline exports remain pure rule/term runners, not full controller exports.
Hardware-native Windows, ARM64, GPU and device execution still need real
target validation; JavaScript and C++ floating formatting edge cases are
not exhaustively proven identical.

## Validation

- 329 native regression checks; 329 simulated Win64 calling-convention checks;
  321 native-disabled regression checks.
- Eight dedicated semantic integration checks on each build, including
  all four execution backends, image compatibility and search modes.
- 50 legacy/extended integration checks including emitted C++ and WASM.
- 73 language checks including all 48 declared CMake test commands
  (executed directly, CMake not available on host).
- 23 reference checks, including inventory of all 171 command heads and
  five block constructs and reference examples on each of four backends.
- Full release benchmark completed. Results are in RESULTS.txt and
  RESULTS_v1.4.1_*.txt. No hardware performance superiority is inferred.

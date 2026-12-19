# EXA 1.4 — Resolved structural control

> For current syntax and semantics, use the [complete EXA 1.4.1 language reference](LANGUAGE.md). This feature note provides background; the complete reference takes precedence if details differ.

The condition is a transformation whose result is matched against a
structural requirement, rather than a CPU comparison flag.

```exa
intrinsics on
slot n = I64.0
until Compute(ge,@n,I64.100) is B1.true within 100 {
    resolve n = Compute(add,@n,I64.1)
}
route @n is I64.100 {
    slot message = Finished
} otherwise {
    slot message = Unexpected
}
expect message == Finished
```

## Three levels of control

- **resolve** computes a normal form and publishes it to a slot. Existing
  `slot` and `set` still store the raw structure, without reducing it.
  The optional `within N` sets the normalization budget (default 1000).
  Failure leaves the destination unchanged. Arena allocations made during
  a failed computation may remain until collection.
- **route / otherwise** normalizes the subject and tests a structural
  pattern. Only the selected block executes. Nonmatching normal forms
  select otherwise, including a stuck non-Boolean term. Match captures do
  not create slots. Use `assert VALUE is PATTERN` to require a match.
- **until** checks the same kind of match before every iteration. It
  accepts a literal iteration cap up to 100,000 and succeeds if the match
  holds after the last allowed iteration. A cap of zero is valid for
  an already satisfied condition. Earlier completed instructions are
  not rolled back if a later iteration fails.

Blocks can nest and can occur in repeat blocks. Source execution is
bounded to 1,000,000 dispatched instructions per imported file, including
control tests and jumps; the existing source-expansion and rewrite budgets
still apply. As before, ordinary instructions execute in source order.
Unselected commands are not evaluated. Structural block syntax is parsed
before execution, but individual command arguments are checked when reached.

## Gate terms

```exa
intrinsics on
rule Rate($x) => Gate(Compute(ge,$x,I64.10),High,Low)
run Rate(Compute(add,I64.7,I64.5))
run Gate(B1.true,I64.8,Compute(div,I64.1,I64.0))
```

With intrinsics enabled, `Gate(condition, chosenIfTrue, chosenIfFalse)`
selects a continuation. A ready B1.true/B1.false or Bool(true)/Bool(false)
condition is consumed in one root rewrite. Full reduction otherwise
advances only the condition, then chooses; if the condition cannot become
a Boolean, reduction fails. As with Compute, an explicit matching user
rule has priority. Root-only operations (e.g. apply and batchapply) take
only one root rewrite and cannot advance a pending condition. Use run,
reduce, resolve, or step for nested reduction. Gate is not a general
change to the existing root-first rule matching order.

Typed comparisons: eq, ne, lt, le, gt, ge on two I64, F64, Int, or Float
values of the same representation. B1 and Bool support eq and ne plus
their existing and/or/xor operations. No implicit numeric conversions.
Typed operations remain opt-in via `intrinsics on`.

The C++ and WASM offline term runners implement Gate and the comparison
operations; they still export rules, not source command blocks. Native
rule JIT can run user-rule transformations around Gate, but typed intrinsic
evaluation remains in the runtime. GPU structural export is not supported
with typed intrinsics enabled.

## Collections

`batchsize NAME into SLOT` returns the size as I64. `batchget NAME INDEX
into SLOT` and `batchset NAME INDEX = VALUE` accept either an unsigned
literal or @slot resolved to a nonnegative I64. Out-of-range indexes are
errors. Batch replacement uses copy-on-write so earlier Banker, Porter,
and queued pipeline snapshots keep their original values.

See gates.exa for a complete executable example.

## Validation

GCC x64 release: 309 regression checks, 309 simulated Win64 ABI checks,
301 native-disabled checks, 50 integration checks, and 64 language checks
(including all 44 CMake-declared test commands, executed directly).
The Gate example passed on Adaptive, Native, Bytecode and Interpreted
backends. Offline C++ and WASM tests include lazy branch selection and
numeric comparisons. Actual Windows/MSVC execution remains unverified.

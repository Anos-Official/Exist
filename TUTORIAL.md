# Learn EXA

> For current syntax and semantics, use the [complete EXA 1.4.1 language reference](LANGUAGE.md). This tutorial is a learning path; the reference covers every command.

EXA is a language for describing **what a piece of information becomes**.
Instead of starting with an instruction such as "move a register" or
"jump to an address", you describe a form of information and the rule
that transforms it. This tutorial teaches the language from scratch.

## 0. Run your first file

Build the repository, then create a text file called `hello.exa`:

```exa
rule Hello($name) => Greeting($name)
run Hello(World)
```

Windows PowerShell:

```powershell
.\build\Release\exa.exe --run hello.exa
```

Linux or macOS, using a CMake build directory:

```sh
./build/exa --run hello.exa
```

You should see:

```text
Greeting(World)
```

A file ending in `.exa` is an EXA program. You may write one instruction
per line, or separate instructions with semicolons.

## 1. Think in terms

An EXA **term** is either a simple symbol or a named structure containing
other terms.

```exa
run Apple
run Pair(Apple, Orange)
run Inventory(Item(Sword), Item(Shield))
```

These contain no matching rules, so they print unchanged. Names are
case-sensitive. A structure may have up to four direct children, and
those children may themselves be structures.

A list can be represented with two symbols:

```exa
run Cons(Apple, Cons(Orange, Nil))
```

There is no special meaning to Apple, Inventory, Cons, or Nil unless you
give them meaning with rules.

## 2. Write a transformation

A rule has two parts:

```exa
rule Open(Closed) => Opened
rule Paint($color, Box) => Box($color)
run Paint(Blue, Box)
```

The left side is a **pattern**; the right side is the **replacement**.
The arrow means "becomes", not equality. A name beginning with a dollar
sign is a pattern capture. It can be reused on the right side.

Rules are tried in declaration order. The first matching rule wins.

```exa
rule Classify(Apple) => Fruit
rule Classify($anything) => Other
run Classify(Apple)
run Classify(Stone)
```

Output: Fruit, then Other. If you put the broad second rule first, it
would match both inputs.

A repeated capture must match the same structural value:

```exa
rule Compare($x, $x) => Equal
rule Compare($x, $y) => Different
run Compare(A, A)
run Compare(A, B)
```

A replacement may use only captures introduced on its own left side.

## 3. Combine rules into an operation

EXA supports structured source files. You can put related rules in a
`rules` block, and group your program under a name. The `rule` keyword
is optional inside such a block.

```exa
program Addition {
    rules {
        Add(Zero, $y) => $y;
        Add(Succ($x), $y) => Succ(Add($x, $y));
    }

    run Add(
        Succ(Succ(Zero)),
        Succ(Zero)
    );
}
```

The result is `Succ(Succ(Succ(Zero)))`. Here Zero represents zero and
each Succ represents one more. You have defined addition using rules,
rather than relying on a built-in numeric operation.

`step TERM` performs at most one rewrite, including a nested rewrite if
needed. `run TERM` continues rewriting until nothing matches or the
rewrite budget is reached. A rule such as `Loop => Loop` does not
terminate, so do not run it without a meaningful stopping condition.

## 4. Keep state in slots

Slots hold named terms. Refer to an existing slot using `@name` in a
ground value. A dollar capture and an at-sign reference have different
purposes: a capture belongs to a rule; a reference reads a named slot.

```exa
program Counter {
    rules {
        Tick($x) => Tick(Succ($x));
    }

    slot counter = Tick(Zero);

    repeat 3 {
        apply counter;
    }

    expect counter == Tick(Succ(Succ(Succ(Zero))));

    slot saved = @counter;
    set counter = Tick(Zero);
    expect saved == Tick(Succ(Succ(Succ(Zero))));
    show counter;
}
```

* `slot NAME = TERM` introduces or replaces a named value.
* `set NAME = TERM` updates an existing slot.
* `@NAME` reads the value currently in a slot.
* `apply NAME` applies one rule at the root of the slot.
* `reduce NAME` fully reduces the slot.
* `show NAME` prints its current value.
* `expect NAME == TERM` checks structural equality and stops the program
  with an error if the expectation fails.

A previously saved value does not change when you update its source slot.
You may nest references, for example `slot pair = Pair(@saved, @counter)`.

## 5. Use practical numbers

Symbols such as `5` are ordinary terms. When you want checked numeric
arithmetic, enable the typed operations and use typed literals.

```exa
intrinsics on
rule Double($x) => Compute(mul, $x, I64.2)
run Double(I64.21)
run Compute(add, F64.1.5, F64.2.5)
```

The expected outputs are `I64.42` and `F64.4`. I64 is a signed 64-bit
integer, F64 is a finite floating-point number, and B1.true/B1.false
are Boolean literals. Arithmetic rejects invalid operations such as
integer overflow or division by zero.

## 6. Process a collection

A batch holds a sequence of terms. A batch transformation applies one
root rewrite independently to each item and preserves the sequence.

```exa
program Orders {
    rules {
        Order(Paid, $id) => Ready($id);
        Order(Pending, $id) => Waiting($id);
    }

    batch orders = [
        Order(Paid, A),
        Order(Pending, B),
        Order(Paid, C)
    ];

    batchapply orders into result;
    batchshow result;
    batchget result 0 into first;
    expect first == Ready(A);
}
```

The source remains unchanged when you choose a different destination.
Indices start at zero. A batch can contain repeated values:

```exa
rule Job($name) => Done($name)
workers 4
batchrepeat work = 50000 Job(Test)
batchapply work into finished
batchshow finished 3
```

With adaptive execution, EXA automatically selects the appropriate
execution units for large batches. You can also use `pipeline work into
finished` to explicitly request a coordinated Modifier pipeline. You
do not need to write rules for the individual Modifiers.

## 7. Search with Depth

Depth is a way to look through a structure until a condition is met.

```exa
slot tree = Tree(Left(Dead, Need(X, X)), Need(Y, Y))
depthslot tree until Need($x, $x)
depthslot tree until Need($x, $x) => Fixed($x)
show tree
```

The first search finds a matching term. The second replaces the first
matching term while leaving the rest of the tree intact. Use `within N`
to limit visits and `levels N` to limit depth.

You can also search branches defined with rules rather than stored in
the original structure:

```exa
rules {
    Expand(Start) => Branch(DeadEnd, Middle);
    Expand(Middle) => Branch(Target(Value));
}
depth Start until Target($value) expand within 20 levels 8
```

## 8. Schedule a task

A task is a named operation that can continue across multiple turns.
The Resume pattern describes its next turn; Commit describes the new
task state and, when present, the updated attached slots.

```exa
rule Resume(Work, $value) => Commit(Done($value), Wrapped($value))
slot left = A
slot right = B
workers 4
thread alpha = Work on left
thread beta = Work on right
pump 10
expect left == Wrapped(A)
expect right == Wrapped(B)
```

`spawn` creates an ordinary cooperative task; `thread` requests
independent parallel work where possible. `pump N` advances up to N
turns. `task NAME` and `tasks` show their states.

Use `Done(result)` to finish a task or `Yield(next)` to let it continue
later. A task that cannot match a Resume rule can wait for its attached
state to change.

## 9. Store, transfer and route information

You can request individual Modifiers when a particular action is wanted.

```exa
rule Job($x) => Done($x)
batch jobs = [Job(A), Job(B), Job(C)]

modstore original batch jobs
modload original into backup
modcopy batch backup into copy
modwork batch jobs into result
batchshow result
```

To describe a reusable event pipeline:

```exa
modroute start to director compute
modroute compute to worker save
modroute save to banker results then deliver
modroute deliver to porter output
modemit start batch jobs
modpump 4
batchshow output
```

Names on the left of modroute are event names; the destination after
banker or porter is a storage key or output name. `then` continues
the event to another topic. `modpump` processes a bounded number of
deliveries. `modstats` shows which units are active. You can use the
automatic `pipeline` instruction instead when you simply want to
transform a batch and publish the result.

## 10. Run several pipelines together

When you have independent collections, submit the work first, then let
EXA execute a concurrent wave.

```exa
pipelinequeue ordersA from jobs into resultA
pipelinequeue ordersB from jobs into resultB
pipelinepump 2
batchshow resultA
batchshow resultB
```

The input is captured when its job is submitted. Changes to the original
batch afterward do not change the queued input. Give concurrent jobs
different output names. If a second job requires the first job's output,
pump the first job before submitting the dependent one.

Large jobs can use several Workers together. Identical inputs may
share their work, so equal results need not be constructed twice.
The output names become available after a successful wave.
Use `pipelinejobs` to check what is pending and `pipelinecancel NAME`
to remove a queued job.

## 11. Make decisions from computed values

EXA can resolve a transformation and match its answer against a pattern.
For example, this counts to 100 with ordinary numbers.

```exa
intrinsics on
slot total = I64.0
until Compute(ge, @total, I64.100) is B1.true within 100 {
    resolve total = Compute(add, @total, I64.1)
}
expect total == I64.100
```

`resolve` evaluates the expression before storing it. The loop checks its
condition before doing anything; it stops as soon as the condition matches
the pattern. The number after `within` limits iterations. If the condition
still does not match when the limit is reached, EXA reports an error.

Choose between two groups of instructions with `route`.

```exa
route Compute(eq, @total, I64.100) is B1.true {
    slot outcome = Finished
} otherwise {
    slot outcome = Incomplete
}
expect outcome == Finished
```

The pattern can be any structural pattern, not just a Boolean literal.
`otherwise` is optional. Captures in a pattern only test the match; they
do not become slots. For a decision inside a transformation, use a Gate.

```exa
rule Grade($score) => Gate(Compute(ge, $score, I64.50), Pass, Retry)
resolve grade = Grade(Compute(add, I64.30, I64.25))
expect grade == Pass
assert Grade(I64.20) is Retry
```

A Gate chooses one branch using a Boolean answer. The branch not chosen
is not evaluated. Use eq, ne, lt, le, gt and ge for numeric comparisons.
`assert` compares the resolved expression with a structural pattern.

### Work with collection indexes

Indexes start at zero. A slot containing an I64 can be used as an index,
so you can calculate where to read or replace an item.

```exa
batch letters = [A, B, C]
batchsize letters into count
resolve lastIndex = Compute(sub, @count, I64.1)
batchset letters @lastIndex = D
batchget letters @lastIndex into lastLetter
expect lastLetter == D
```

### Moving typed data between systems

The DataBank is separate from structural slots. Use the explicit bridge
to turn a scalar into a typed term and back.

```exa
data precise = float 0.0000000001
datatoslot precise into preciseTerm
expect preciseTerm == F64.1e-10
slottodata preciseTerm into restoredPrecise
```

For numeric folding, resolve each accumulator before using it for the
next item.

```exa
rule SumStep($a,$b) => Compute(add,$a,$b)
batch amounts = [I64.1,I64.2,I64.3]
fold amounts using SumStep from I64.0 into sumAmount resolved
expect sumAmount == I64.6
```

## 12. Build a complete program

Try [language.exa](language.exa). It uses rules, structural arithmetic,
slots, references, assertions, a repeat block and an automatically
delegated batch pipeline.

Suggested practice:

1. Add a rule for subtracting one from a structural number.
2. Make a list operation that replaces the head of Cons.
3. Add a new kind of order to the Orders program.
4. Route an order batch through a processing and storage pipeline.
5. Use Depth to find the first ready order in a tree of orders.

## Syntax quick reference

| Syntax | Meaning |
| --- | --- |
| `Name` | Symbol |
| `Name(A, B)` | Structured term |
| `$x` | Capture in a rule or search pattern |
| `@name` | Read a slot in a ground expression |
| `rule PATTERN => TERM` | Declare a transformation |
| `program Name { ... }` | Group a program |
| `rules { ... }` | Group rule declarations |
| `repeat N { ... }` | Execute a block N times |
| `route VALUE is PATTERN { ... }` | Execute a block if a resolved value matches |
| `until VALUE is PATTERN within N { ... }` | Repeat until a resolved match |
| `Gate(CONDITION, YES, NO)` | Select one continuation |
| `resolve NAME = VALUE` | Reduce and store |
| `# comment` | Comment to the end of the line |
| `;` | Separate statements on one line |

Braces group instructions, parentheses group children of a term, and
square brackets group batch items. A program can still be written
without any blocks or semicolons, one command per line. Rule declarations
are processed in order, and blocks do not introduce a new variable scope.
Names are case-sensitive. Pattern captures are local to their own rule.

For more operations, see [LANGUAGE.md](LANGUAGE.md), [BATCHING.md](BATCHING.md),
[CONCURRENCY_DEPTH.md](CONCURRENCY_DEPTH.md) and [MODIFIERS.md](MODIFIERS.md).

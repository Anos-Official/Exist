# EXA 1.4.1 — Complete Language and Command Reference

This is the authoritative reference for the EXA 1.4.1 **controller CLI**.
It describes what the shipped runtime accepts, not a proposed syntax.
[TUTORIAL.md](TUTORIAL.md) teaches the language in order; older feature
documents are historical and may describe earlier behavior. If they
disagree with this manual, use this manual. See [reference_check.py](reference_check.py)
for automated command-coverage and executable example verification.

## Contents

1. [Notation and lexical grammar](#1-notation-and-lexical-grammar)
2. [Values, literals and typed computation](#2-values-literals-and-typed-computation)
3. [Evaluation order and rules](#3-evaluation-order-and-rules)
4. [Source blocks, slots and control](#4-source-blocks-slots-and-control)
5. [Batches and Modifiers](#5-batches-and-modifiers)
6. [Scheduler, tasks and channels](#6-scheduler-tasks-and-channels)
7. [Memory, snapshots and branches](#7-memory-snapshots-and-branches)
8. [Flow, Fold, Depth and Search](#8-flow-fold-depth-and-search)
9. [DataBank, records and Fields](#9-databank-records-and-fields)
10. [Modules and rule images](#10-modules-and-rule-images)
11. [Host, files, adapters and export](#11-host-files-adapters-and-export)
12. [Inspection and replay](#12-inspection-and-replay)
13. [Context matrix and error behavior](#13-context-matrix-and-error-behavior)
14. [Names and reserved vocabulary](#14-names-and-reserved-vocabulary)

## 1. Notation and lexical grammar

Every `syntax` block below lists accepted command forms. Uppercase labels
such as SLOT, VALUE, N, and FILE are placeholders, not literal words.
Square brackets in these blocks mean optional syntax; braces around
metavariables in batch/name grammar mean repetition. Quoted punctuation
in syntax blocks is literal (type the punctuation, not the quotes).
Braces around STATEMENTS or RULE_DECLARATIONS are literal block delimiters.
A vertical bar means alternatives; an ellipsis means repetition.
Commas shown between arguments are literal commas. Spaces separate words.
Unless a parameter is explicitly optional, it is required. No extra
arguments are accepted.

```text
SOURCE      = { STATEMENT separated by newline or ";" }
STATEMENT   = COMMAND | PROGRAM_BLOCK | RULES_BLOCK | REPEAT_BLOCK
              | ROUTE_BLOCK | UNTIL_BLOCK
VALUE       = "@" NAME | SYMBOL [ "(" [ VALUE { "," VALUE } ] ")" ]
PATTERN     = "$" NAME | SYMBOL [ "(" [ PATTERN { "," PATTERN } ] ")" ]
REPLACEMENT = PATTERN (all captures must already be bound)
GROUND      = SYMBOL [ "(" [ GROUND { "," GROUND } ] ")" ]
NAME_LIST   = NAME { "," NAME }
INDEX       = N | "@" SLOT
ON_OFF      = "on" | "off"
PACKET      = "=" VALUE | KIND NAME
KIND        = "slot" | "batch" | "data"
ARITH       = "add" | "sub" | "mul" | "div"
```

- NAME and SYMBOL share the runtime name tokenizer. Typically use
  `[A-Za-z_][A-Za-z0-9_.]*`. The tokenizer actually accepts a nonempty
  sequence of alphanumeric characters, underscores and dots, also a
  leading minus immediately before a digit, and a plus/minus immediately
  after a dot, e or E and before a digit. It does not accept a leading plus,
  hyphens in ordinary names, spaces, or quoted names. NAMEs are case-sensitive.
  A program block name is narrower: letters/underscore followed by
  letters/digits/underscore (no dots).
- N is a nonnegative decimal integer token, subject to the bounds given
  below. SIGNED is a decimal signed int64 token. FLOAT is a finite
  numeric token parsed as a double; see §2. QUOTED is a double-quoted string; FILE is a QUOTED path.
  Unsigned source arguments reject signs, including -0. Bounds apply after parsing.
- Newlines and semicolons separate statements outside parentheses and
  brackets. A newline inside parentheses/brackets or immediately after
  a trailing = or => continues a statement. Comments begin with # outside
  quotes and end at a physical newline.
- Double quoted text is accepted only in specific command arguments,
  **not in structural terms**. Escapes: `\"` (quote), `\\` (backslash),
  `\n` (newline), `\t` (tab); no other escapes or physical newline.
- A term has 0–4 children, at most 64 levels of source recursion. Empty
  parentheses create the same zero-arity symbol as the bare name.
  Patterns/replacements are limited to 16 distinct captures per command;
  repeated captures enforce exact structural equality. A capture is not
  a slot, and @slot is not allowed in a pattern or replacement.
- Source size cap 8 MiB; 100,000 lexical tokens and expanded instructions,
  32 MiB expanded instruction text, 16 nested blocks. Repeat is literal
  expansion (0–100,000); source execution cap 1,000,000 dispatches per
  imported file. Rules are global and appended in execution order.

## 2. Values, literals and typed computation

### Structural vs. DataBank values

EXA has two separate value systems. Structural terms live in slots,
batches, tasks, rules, channels, Flow, and search. DataBank values
(created with `data`, `field`, etc.) live in a separately named bank.
Neither @data nor $capture reads a DataBank value. Use explicit lossless scalar/text/buffer bridges datatoslot and slottodata; arrays and records stay in the DataBank.

| Input | Meaning |
| --- | --- |
| Zero, A, 100, -42, 1e-10 | ordinary zero-child symbols (not automatically numeric) |
| Box(A), Pair(A,B) | structural records |
| I64.42, I64.-42 | packed signed 64-bit integer |
| F64.2.5, F64.-2.5 | packed 64-bit floating point |
| F64.0.0000000001 | valid packed float, equivalent to F64.1e-10 |
| F64.1e-10, F64.1E+10 | valid scientific notation |
| Int(42), Float(1e-10) | boxed structural constructors, numeric when consumed by Compute |
| Bool(true), Bool(false) | boxed Boolean |
| B1.true, B1.false | packed Boolean |
| true, false, True, False | distinct ordinary symbols |
| "hello world" | quoted argument only; not a structural expression |
| data text = string "hello world" | immutable DataBank string |

A decimal float can use an integer part, decimal point and optional
exponent, e.g. `0.5`, `1e-10`, `-2.5E+3`. The supported conventional
portable forms are decimal and scientific notation. Integers use decimal parsing; floats require a complete decimal or scientific token and a finite double. Representable subnormals are accepted; overflow and nonzero literals rounded to zero are rejected. E.g. the leading plus
is not accepted for `Float(+1)` or a standalone data number; it is
accepted after the packed prefix in `F64.+1`. A leading negative decimal
point without a digit (`-.5`) isn't a valid NAME start. Hexadecimal float spellings are rejected. F64.5e-324 is valid (the smallest positive representable double).

Packed prefixes I64., F64., B1. are reserved at the arena level: an invalid
suffix errors at construction, and packed atoms cannot have children.
Integer range is -9223372036854775808 through 9223372036854775807.
Packed numeric literals are canonicalized: different spellings of the
same value become the same structural atom, e.g. F64.1.0 and F64.1,
and F64.-0.0 and F64.0. Floating display may use exponent notation or
more digits than the input to round-trip the double.

Boxed forms are ordinary structures; constructing `Int(Bad)` is allowed.
Compute validates the contents only when it attempts the numeric operation.
`Float(1.0)` and `Float(1)` are **structurally unequal** despite being
numerically equal. Packed and boxed types are not interchangeable.

```exa
intrinsics on
slot tiny = F64.0.0000000001
expect tiny == F64.1e-10
run 1e-10
run Compute(eq,Float(1.0),Float(1))
# Bool(true)
run Compute(eq,F64.1,F64.1.0)
# B1.true
```

### Compute: complete operation table

Enable with `intrinsics on` (default off). Syntax is structural:
`Compute(OP, LEFT, RIGHT)`. Both operands must have the same type
and the same representation. No implicit promotions or casts.

| Operand type | Exact supported operation symbols | Result |
| --- | --- | --- |
| I64, Int | add, sub, mul, div | original integer representation |
| I64, Int | eq, ne, lt, le, gt, ge | B1 or Bool respectively |
| F64, Float | add, sub, mul, div | original float representation |
| F64, Float | eq, ne, lt, le, gt, ge | B1 or Bool respectively |
| B1, Bool | and, or, xor, eq, ne | original Boolean representation |

There is no mod, pow, unary minus, not, transcendental function, string
concatenation, bit shifting, or implicit conversion primitive in Compute.
Use rules to implement additional operations. Integer div truncates
toward zero. Integer overflow, divisor zero, INT64_MIN / -1, nonfinite
float results and unsupported operations on ready typed operands throw.
Floating numeric comparisons are exact double comparisons, not tolerance
tests. Boolean and/or/xor evaluate both operands; they do **not**
short-circuit. Use Gate for lazy branch selection.

## 3. Evaluation order and rules

### Exact order

At each visited term, the engine first tries **user rules at the root**,
in registration order. It does **not** reduce arguments before matching.
The first matching rule wins, including wildcard rules and those with
equality/ground guards. It substitutes the bound structures verbatim.

If no root user rule matches and intrinsics are enabled, the runtime tries
a root intrinsic. Compute can run only with ready typed operands; it
defers when operands are not yet typed/ready. Invalid ready typed operands
can error instead. Gate can select immediately if its condition is a
recognized Boolean; otherwise it defers. These are fallback intrinsics,
not exceptions to user-rule priority.

A nested step first attempts the root as described above. If no root
rewrite succeeds, it tries the children recursively from left to right,
stopping at the first successful rewrite and reconstructing the path.
A pending intrinsic Gate is special: only its condition is traversed.
If that condition reaches a non-Boolean normal form it errors; its
unchosen branch is never reduced by the intrinsic. Ready Gate consumes
one root step. Explicit user rules matching Gate still take priority.

`run`, `resolve`, `reduce` repeat nested steps until there is no rewrite.
`step` makes at most one nested step. `apply` and `batchapply` each
attempt only a root rewrite (per item for batch). A root no-match is not
an error: the original structure is retained. Root-only operations cannot
advance a nested pending Gate or Compute. Full normalization is not a
promise that a term becomes numeric; a stuck term can be a normal form.

```exa
intrinsics on
rule TestRoot($x) => Captured($x)
run TestRoot(Compute(add,I64.2,I64.3))
# Captured(I64.5)
step TestRoot(Compute(add,I64.2,I64.3))
# Captured(Compute(add, I64.2, I64.3))
slot x = TestRoot(Compute(add,I64.2,I64.3))
apply x
# Captured(Compute(add, I64.2, I64.3))
reduce x
# Captured(I64.5)
run Gate(Compute(gt,I64.5,I64.2),Good,Compute(div,I64.1,I64.0))
# Good
```

### Rules and guards

```syntax
rule PATTERN [when GUARD [, GUARD ...]] => REPLACEMENT
```

GUARD = `$capture == $capture` or `$capture is GROUND`.
Guard variables must appear in the left pattern; the ground constraint
cannot include $ or @. These are structural constraints, **not arbitrary
numeric predicates**. For numeric decisions use Compute and Gate.
Contradictory ground guards are rejected. Rules cannot be removed by a
source command. Registration and matching are case-sensitive.

```exa
rules {
    MatchPair($a,$b) when $a == $b => Same($a)
    MatchPair($a,$b) => Different($a,$b)
    Classify($x) => Gate(Compute(ge,$x,I64.10),High,Low)
}
```

## 4. Source blocks, slots and control

```syntax
program NAME { STATEMENTS }
rules { RULE_DECLARATIONS }
repeat N { STATEMENTS }
route VALUE is PATTERN { STATEMENTS } [otherwise { STATEMENTS }]
until VALUE is PATTERN within N { STATEMENTS }
intrinsics ON_OFF
run VALUE [within N]
step VALUE
slot SLOT = VALUE
set SLOT = VALUE
resolve SLOT = VALUE [within N]
show SLOT
apply SLOT
reduce SLOT
expect SLOT == VALUE
assert VALUE is PATTERN
exchange SLOT SLOT
workers N
autobatch ON_OFF
applymany NAME_LIST
```

- program groups a source file (top-level only); rules groups rule
  declarations (the rule prefix is optional inside it). Blocks do not
  create scopes. Repeat expands the body N times.
- route evaluates the subject to normal form, matches the pattern and
  executes only the selected block; otherwise is optional. until checks
  before every iteration and again after the last permitted iteration.
  The iteration cap is 0–100,000. A nonmatch selects otherwise or continues
  the loop; a stuck non-Boolean term is just a nonmatch unless the pattern
  matches it. Pattern captures do not become accessible variables.
- slot creates/replaces; set requires an existing slot. Both store raw
  terms; @ reads the current immutable slot root. resolve normalizes
  before creating/replacing the destination. show displays raw value.
- run and resolve accept normalization budgets 0–1,000,000 (default
  1,000); reduce uses 1,000. The budget counts successful rewrites, not the final no-match probe. A one-rewrite normal form succeeds within 1; within 0 succeeds only for an already-normal term. step does not take a budget.
- expect compares the existing raw slot with raw VALUE; assert normalizes
  VALUE and matches a pattern. Neither stores the result.
- exchange applies a single focused rewrite to World(oldA,oldB), expecting
  World(newA,newB). Slots must exist and be distinct. No root match prints
  no match; invalid output shape errors; valid output commits both.
- workers 1–8 sets the shared concurrency width (default 2).
- autobatch groups up to 64 consecutive apply commands on distinct existing
  slots within a file, only when intrinsics are off and not interpreted.
  applymany attempts one root rewrite for each distinct named slot and
  validates/publishes the group together (at most 1024 slots).

```exa
intrinsics on
slot counter = I64.0
until Compute(ge,@counter,I64.100) is B1.true within 100 {
    resolve counter = Compute(add,@counter,I64.1)
}
route @counter is I64.100 {
    slot status = Finished
} otherwise {
    slot status = Unexpected
}
expect status == Finished
assert Compute(eq,@counter,I64.100) is B1.true
```

## 5. Batches and Modifiers

### Batch commands

```syntax
batch BATCH = "[" [VALUE {"," VALUE}] "]"
batchrepeat BATCH = N VALUE
batchpush BATCH VALUE
batchpushslot BATCH SLOT
batchget BATCH INDEX into SLOT
batchset BATCH INDEX = VALUE
batchsize BATCH into SLOT
batchshow BATCH [N]
batchdrop BATCH
batchapply BATCH [into BATCH]
batchchain SRC DST N
batchstats
```

The brackets in batch syntax are literal. An empty batch is `[]`.
A batch is an ordered list of structural values, not a term constructor or
DataBank Field. Creation replaces a named batch. batchrepeat repeats the
same raw value N times (including zero); pushes append raw handles.
batchget/batchset use zero-based indices. INDEX is either a literal or @slot
normalized to a nonnegative I64 atom. batchsize writes a packed I64 count.
batchshow defaults to 32 entries; batchdrop releases the name.
batchapply applies one root rewrite per item, retaining unmatched input;
destination defaults to the source. batchchain runs N root-rewrite rounds
(0–1,000), with no intermediate named results. batchstats reports the last
batch work statistics. Limits: 1,000,000 items per batch, 2,000,000 named
items total. Batches copied or captured earlier remain immutable snapshots.

### Modifier commands

```syntax
modifiers ON_OFF
modstats
modtrim
modstore KEY PACKET
modload KEY into NAME
moddrop KEY
modmemo SLOT into SLOT
modcopy KIND SRC into DST
modwork KIND SRC into DST
modroute TOPIC to worker TOPIC
modroute TOPIC to director TOPIC
modroute TOPIC to banker KEY [then TOPIC]
modroute TOPIC to porter NAME [then TOPIC]
modemit TOPIC PACKET
modpump N
modcancel
pipeline SRC into DST
pipelinequeue JOB from SRC into DST
pipelinepump [N]
pipelinejobs
pipelinecancel JOB
```

PACKET accepts either `= VALUE`, `slot SLOT`, `batch BATCH`, or
`data DATA`. KIND is slot/batch/data, subject to the table below.

| Role / command | Structural slot or = VALUE | Batch | DataBank value |
| --- | --- | --- | --- |
| Banker store / modload | yes | yes | yes |
| Porter / modcopy | yes | yes | yes |
| Director forwarding / modemit | yes | yes | yes |
| Worker / modwork | one root rewrite | one root rewrite per item | **no** (runtime error) |
| modmemo | one root rewrite of slot | no | no |
| pipeline / pipelinequeue | no | yes | no |

Worker also executes **specific** fieldmap, fieldzip, floatmap and floatzip
commands automatically for suitable sizes. This does not make a generic
data packet acceptable to a Worker route. Banker keys, event topics,
slots, batches and DataBank names are separate. Porter chooses destination
namespace based on packet type. modmemo caches weakly while safe
(disabled in intrinsic mode), not a full reduction. modtrim retires idle
units while preserving named storage and pending routes. modifiers sets
automatic delegation, not access to explicit Modifier commands.

Director routes specify the destination for a topic. Worker transforms
and forwards to its target topic; Director forwards unchanged; Banker
stores under target key; Porter publishes to target name. Only Banker
and Porter take optional then (another topic), otherwise the event ends.
One delivery per modpump step (max 1,000,000). Transitions to missing
topics error on pump; modemit requires an existing first topic.
modcancel removes the oldest queued event, or prints empty. Routing is
FIFO, bounded, and can be cyclic. Queue/routes ≤4096 each; packet storage
budget 64 MiB. Banker keys ≤4096 and logical storage ≤64 MiB.

```exa
rule Job($x) => Done($x)
batch jobs = [Job(A),Job(B)]
modroute start to worker save
modroute save to banker stored then out
modroute out to porter result
modemit start batch jobs
modpump 3
batchshow result
```

pipeline immediately transforms a batch and publishes it. pipelinequeue
captures its source snapshot and reserves a unique pending job and output
name; rules are evaluated at pump time. pipelinepump selects one
concurrent wave, default/max 256 jobs, at most 1,000,000 occurrences;
pending queue at most 256 jobs and 2,000,000 occurrences. Smaller budgets
are allowed. A successful wave publishes all validated results together;
a failed wave leaves queued jobs and destination batches intact.
pipelinejobs lists pending work; pipelinecancel removes a named pending
job (reports not pending if absent). No background progress between pumps.

```exa
workers 4
pipelinequeue a from jobs into first
pipelinequeue b from jobs into second
pipelinepump 2
```

## 6. Scheduler, tasks and channels

```syntax
spawn TASK = VALUE [on NAME_LIST]
thread TASK = VALUE [on NAME_LIST]
transaction TASK = VALUE [on NAME_LIST]
threadtransaction TASK = VALUE [on NAME_LIST]
pump [N]
task TASK
tasks
wake TASK
cancel TASK
forget TASK
frontier
priority TASK SIGNED [N]
taskgroup TASK GROUP
groupcancel GROUP
groupdone GROUP
join TASK into SLOT
speculation ON_OFF
channel CHANNEL N on SLOT
send CHANNEL VALUE
recv CHANNEL into SLOT
pulse SLOT VALUE
```

Tasks retain a structural continuation and an ordered list of **existing,
distinct structural slots**. A slot can hold any structural value, including
I64/F64/B1, Int/Float/Bool, or a raw Compute expression. Tasks cannot
attach directly to DataBank objects, batch names or Flow nodes. The
scheduler does not special-case typed slot contents or automatically
normalize them. spawn/thread attach at most three slots; transaction /
threadtransaction use a list and permit up to 1024 slots. 100,000
lifetime tasks. thread requests parallel proposals; overlap and policy
may cause serial execution. speculation on allows overlapping proposals
with version validation and deterministic retry; off is disjoint policy.

A compact task turn constructs the following root and attempts **one**
rewrite, not nested reduction:

```text
Resume(continuation, slotValue1, ...)
    => Commit(directive, newSlotValue1, ...)
```

The input and output contain exactly one continuation/directive followed
by the same number of slots (0–3). For a wide transaction the protocol is:

```text
ResumeTxn(continuation, TxnCons(value1, TxnCons(value2, TxnNil)))
    => CommitTxn(directive, TxnCons(newValue1, TxnCons(newValue2, TxnNil)))
```

For zero dependencies use TxnNil. The directive must be one of:

| Directive | Meaning |
| --- | --- |
| Yield(next) | Requeue this task for a later turn |
| Wait(next) | Park until an attached slot changes or a manual wake |
| After(N,next) | Sleep for N logical ticks (plain or packed I64 integer atom, 0–1,000,000,000) |
| Done(result) | Finish and retain result |
| Fork(parentNext,childNext) | Continue parent and spawn child with inherited dependencies/mode/group/priority; generated name parent.serial |
| Join(taskName,next) | Wait for named task; successful result resumes as Joined(result,next), failure as JoinFailed(next) |

An unmatched Resume parks until slot changes, manual wake or rule additions.
The scheduler validates Commit's arity, the entire directive and new slots
before ordinary logical publication. A wrong shape faults the task; it does
not terminate the entire script. Join cycles fault. A task's own changes do
not wake itself. A root rewrite may return raw Compute as a new slot value. The scheduler does not generally reduce payloads. With intrinsics enabled, a Gate in directive position progresses only until selecting a valid directive; its rejected branch is not evaluated. The selected directive payload remains raw.

```exa
slot number = I64.10
rule Resume(Work,$x) => Commit(Done($x),$x)
thread taskA = Work on number
pump 1
join taskA into answer
expect answer == I64.10
```

pump advances at most N turns (default 1,000, max 1,000,000), advances
logical timers, prints turns/tick/idle or pending. task/tasks show state,
continuation and counters; frontier shows scheduler summary. wake/cancel
can report no change; waiting for a Join cannot be manually woken.
forget requires a terminal task. priority accepts -100..100 and optional
absolute deadline tick hint (not wall time); groups permit cancellation and
completion checks. join is controller-side polling: only a done task
writes the destination, otherwise prints pending/failed.

channel creates bounded FIFO (capacity 1–100,000), creates/replaces the
signal slot with Count(0); each channel requires a distinct signal name.
send enqueues an unreduced structural VALUE, updates signal to Count(N),
prints sent/full; full doesn't enqueue. recv publishes front value and
updated Count together then removes message, prints received/empty; cannot
receive into its own signal slot. Empty leaves destination unchanged.
pulse puts Pulse(sequence,VALUE) in a slot with increasing per-slot
sequence, even for repeated payloads. Neither channels nor pulse perform
ordinary user-rule normalization.

```exa
channel inbox 4 on signal
send inbox I64.42
recv inbox into message
expect message == I64.42
expect signal == Count(0)
```

## 7. Memory, snapshots and branches

```syntax
memorylimit N
collect
collectminor
pin NAME VALUE
unpin NAME
region NAME VALUE
regionlimit NAME N
release NAME
intern SLOT VALUE
hash VALUE
branch BRANCH on NAME_LIST
branchset BRANCH SLOT = VALUE
branchrun BRANCH SLOT
branchshow BRANCH SLOT
merge BRANCH
discard BRANCH
```

memorylimit sets the maximum live structural nodes, 0–1,000,000
(default 1,000,000); cannot be below current live count. This is not a
limit on total process memory. collect reclaims unreachable compound
nodes; collectminor reclaims young ones and promotes survivors. Named
slots, batches, channels, pending tasks, Flow/search/journal state,
Banker/Director/pipeline snapshots, pins and regions retain their
structural roots. Atoms are retained by the arena. Collection is
explicit, so long-running numeric loops may need periodic collect.

pin creates/replaces a named retained root; unpin releases it.
region appends a retained root to a named lifetime group, default
100,000 roots; regionlimit sets a positive limit up to 1,000,000.
release drops the whole region. Regions are not separate physical heaps.
intern stores a structurally equal reused term when possible; hash
prints a structural hash, not an identity or persistent security digest.

branch captures the named existing distinct slots, including versions,
up to 1024. branchset changes only one captured slot to a raw value;
@slot still reads the live controller slot, not the branch's local value.
branchrun **fully normalizes** one branch-local slot with the default
1,000 budget, then prints it; branchshow only reads. merge validates the
version of every captured slot and atomically publishes changed slots
if unchanged, printing merged; on conflict prints conflict and retains
the branch. discard releases the branch. Merge does not execute rules.

```exa
slot balance = I64.5
branch trial on balance
branchset trial balance = Compute(add,I64.5,I64.2)
branchrun trial balance
expect balance == I64.5
merge trial
expect balance == I64.7
```

## 8. Flow, Fold, Depth and Search

### Flow and Fold

```syntax
flowinput NODE on SLOT
flownode NODE = SYMBOL [on NAME_LIST]
flowrun NODE [into SLOT]
flowshow NODE
flowclear
fold BATCH using SYMBOL from VALUE into SLOT [resolved]
```

Flow is an ordered dependency graph, up to 10,000 uniquely named nodes.
A flowinput references an existing structural slot; flownode declares a
constructor tag and up to four already declared dependencies, in argument
order. With no dependencies the node constructs a zero-child symbol.
flowrun evaluates only the target's ancestors, taking the current source
slot values. Each derived node attempts **one root rewrite** of
SYMBOL(dependencyResults), preserving it if unmatched. Results of clean
nodes are reused by exact input handles and rule revision; dependent
layers may execute in parallel. Successful runs publish caches and
optionally place the target value in a slot. flowshow displays the last
evaluated cached value, not a fresh computation. flowclear releases
the whole graph. The cache key includes intrinsic mode, so changing the setting automatically invalidates incompatible results.

Fold is an ordered left reduction over a batch, using exactly one root
rewrite of SYMBOL(accumulator,item) per item. No-match is an error.
An empty batch returns the raw seed. By default Fold keeps raw accumulators; optional resolved normalizes the seed and each returned accumulator, enabling numeric reductions. Each item still requires a matching root rewrite.

```exa
rule Paint($x) => Painted($x)
slot color = Red
flowinput source on color
flownode result = Paint on source
flowrun result into painted
expect painted == Painted(Red)
flowshow result
flowclear
batch ingredients = [A,B,C]
rule Append($acc,$item) => Pair($acc,$item)
fold ingredients using Append from Seed into combined
expect combined == Pair(Pair(Pair(Seed,A),B),C)
```

### Depth: one bounded traversal

```syntax
depth VALUE until PATTERN [DEPTH_OPTION ...]
depthslot SLOT until PATTERN [=> REPLACEMENT] [DEPTH_OPTION ...]
```

DEPTH_OPTION = `expand` | `within N` | `levels N`, in any order.
Defaults: structural DFS, 1,000 node visits, 512 levels. Visit limit
0–1,000,000; level limit 0–512. Root counts as a visit and has level zero.
Depth searches raw terms (not normalized), testing root before children,
left to right. Found/budget/depth-limit/exhausted are printed with visit
details; not finding a match is a status, not an exception.

expand replaces traversal of existing children with one rule-root request
`Expand(state) => Branch(child1,...)`. No matching expansion leaves a
terminal branch; Branch has at most four children (bare Branch is empty).
A match is tested before expanding. Generative expansion is not normal
evaluation of the input. Parallel previews retain the original search
order; use structural user rules for expansion rather than pending
intrinsics. depthslot with => performs replacement at the first found
path, with captures from the matched pattern. Editing requires structural
depthslot without expand; captures in the replacement must be bound.
No match leaves the slot unchanged.

```exa
slot tree = Tree(Left(Need(A)),Need(B))
depthslot tree until Need($x) => Found($x)
expect tree == Tree(Left(Found(A)),Need(B))
```

### Resumable search

```syntax
search SESSION = VALUE until PATTERN [SEARCH_OPTION ...]
searchpump SESSION N
searchget SESSION into SLOT
searchrebase SESSION VALUE
searchcancel SESSION
```

SEARCH_OPTION = `dfs` | `bfs` | `priority` | `expand` |
`unique` | `constraint` | `levels N` | `prune PATTERN`.
Options may occur in any order; last order/level/prune wins. Default DFS,
structural traversal, 512 levels, no deduplication/pruning/constraint.
128 sessions, 100,000 queued candidates, 1,000,000 lifetime visits.
searchpump N (0–1,000,000) advances a session until a match, visit budget,
or empty frontier. Each matching branch is terminal; later pumps continue
remaining branches. searchget reads the most recent successful match and
errors if none yet. A subsequent exhausted pump does not clear last result.
searchcancel releases the session; searchrebase resets its root/frontier,
visits and last result, retaining compatible memo entries. Adding rules or toggling intrinsics invalidates a session until rebased; rebase discards mode-dependent memo entries.

DFS is left-first depth-first; BFS visits by depth; priority uses one
root rule `Rank(state) => integerAtom` (plain signed integer or I64),
lowest first with insertion-order ties. expand uses the Depth protocol.
unique uses structural equality to skip seen values. prune skips a
nonmatching candidate's descendants if its raw structure matches the
specified pattern. constraint accepts a goal-pattern match only if
`Check(candidate)` rewrites to the plain atom True. With intrinsics enabled, Rank and Check results are normalized; Check also accepts B1.true or Bool(true). Otherwise the candidate may continue expanding. Check, True and False are now global protocol names in modules.

```exa
search finder = Tree(Deep(Hit(A)),Hit(B)) until Hit($x) bfs
searchpump finder 100
searchget finder into firstHit
expect firstHit == Hit(B)
searchpump finder 100
searchget finder into secondHit
expect secondHit == Hit(A)
searchcancel finder
```

## 9. DataBank, records and Fields

### Scalar data and records

```syntax
data NAME = int SIGNED
data NAME = float FLOAT
data NAME = bool true|false
data NAME = string QUOTED
data NAME = buffer QUOTED
dataop DST OP LEFT RIGHT
datacopy SRC DST
datadrop DATA
datashow DATA
datatoslot DATA into SLOT
slottodata SLOT into DATA
record NAME KEY=DATA [, KEY=DATA ...]
recordget RECORD KEY DST
recordset RECORD KEY DATA DST
datalimit N
```

DataBank names are separate from structural slots. A data command creates
or replaces a typed independent value, not a term. Buffer stores the
bytes of the quoted string, including recognized escapes; it is not an
array of numeric byte literals. Each record key refers to an existing
DataBank value; recordget shares that value under DST; recordset creates
an updated immutable record, possibly replacing the original name if
DST equals RECORD. Duplicate keys in a declaration error.

dataop applies exactly the following operations to two same-type
DataBank values. Note that this list differs from Compute.

| Type | Supported OP |
| --- | --- |
| int | add, sub, mul, div, eq, ne, lt, le, gt, ge |
| float | add, sub, mul, div, eq, ne, lt, le, gt, ge |
| bool | and, or, xor, eq, ne |
| string | concat, eq, ne |
| buffer, record, fields | none via dataop |

Comparisons return DataBank bool; string add is not supported. No mixed types.
datacopy shares the immutable payload; datadrop releases only its name.
datashow displays scalar or compound descriptions.

**Breaking correction in 1.4.1:** datatoslot converts DataBank int, float,
bool, text and buffer to I64, F64, B1, Text.HEX and Bytes.HEX respectively.
slottodata reverses this conversion for the corresponding zero-arity atoms.
Text and Bytes use lowercase hexadecimal bytes (two digits per byte;
empty text is Text.). They are parseable structural atoms, not quoted
term syntax. Malformed hex and unsupported types error. Float conversion
preserves the finite numeric value (packed zero is canonical, so the sign
of negative zero is not retained). Float display now uses sufficient precision to round-trip finite doubles.
Fields/records do not convert through this scalar bridge.

```exa
data preciseNumber = float 1e-10
datatoslot preciseNumber into typedNumber
expect typedNumber == F64.1e-10
slottodata typedNumber into restoredNumber
dataop equalNumber eq preciseNumber restoredNumber
datatoslot equalNumber into sameNumber
expect sameNumber == B1.true
```

datalimit sets the DataBank's reachable payload budget in bytes, default
64 MiB, maximum 1 GiB, not below current usage. It is not a global memory
cap on independently retained Modifier payloads. String arguments and
concatenations are limited to 1,000,000 bytes.

```exa
data greeting = string "hello "
data subject = string "world"
dataop message concat greeting subject
record r text=message,original=greeting
recordget r text saved
datashow saved
# hello world
```

### Integer Fields and float Fields

```syntax
field NAME ROWS COLS SIGNED
fieldset NAME ROW COL SIGNED
fieldget SRC ROW COL DST
fieldmap SRC DST ARITH SIGNED
fieldzip LEFT RIGHT DST ARITH
fieldsum SRC DST
fieldstencil SRC DST
fieldregion SRC DST ROW COL ROWS COLS
fieldmatmul LEFT RIGHT DST
fieldconvolve SRC KERNEL DST
floatfield NAME ROWS COLS FLOAT
floatmap SRC DST ARITH FLOAT
floatzip LEFT RIGHT DST ARITH
floatsum SRC DST
floatget SRC ROW COL DST
floatset NAME ROW COL FLOAT
floatregion SRC DST ROW COL ROWS COLS
floatstencil SRC DST
floatmatmul LEFT RIGHT DST
floatconvolve SRC KERNEL DST
```

Rows, columns, coordinates and dimensions are literal N arguments, not
slots. Fields require positive dimensions with rows×cols ≤1,000,000.
Indexes are zero based. field and floatfield fill an entire row-major
2D array with the supplied scalar. A vector is just a 1×N or N×1 Field.

| Command | Computation / result |
| --- | --- |
| fieldset | Replace one integer cell in named Field, preserving prior snapshots |
| fieldget | Store one integer cell as DataBank int |
| fieldmap / floatmap | Apply cell OP scalar to each cell |
| fieldzip / floatzip | Apply LEFT[i] OP RIGHT[i] elementwise; identical shapes required |
| fieldsum / floatsum | Reduce in row-major order to DataBank int / float |
| fieldstencil | Sum each center cell **plus** its existing up/down/left/right neighbors; same shape |
| fieldregion | Copy rectangular in-bounds subregion starting at ROW,COL |
| fieldmatmul | Matrix multiplication; LEFT.cols = RIGHT.rows; output LEFT.rows×RIGHT.cols |
| fieldconvolve | True zero-padded convolution (kernel flipped in both axes); output same shape as SRC |

Integer operations check overflow; division by zero, shape mismatch and
bounds errors fail before output publication. Matrix multiplication has
a 100,000,000 multiply-add work bound; convolution requires odd kernel
dimensions ≤15 and at most 100,000,000 cell×kernel products. Float
operations are finite-double arithmetic; nonfinite results fail before
publication. Float Fields now provide corresponding get, set, region, stencil, matrix multiplication and convolution with the same dimensions and work bounds. Floatget returns DataBank float. DataBank Field
commands do not use structural user rules or Compute. map/zip
automatically use available CPU lanes and applicable SIMD paths; their
data is not implicitly sent to a real GPU.

```exa
field grid 2 3 1
fieldset grid 0 1 9
fieldmap grid doubled mul 2
fieldget doubled 0 1 cell
datashow cell
# 18
fieldsum doubled sum
datashow sum
# 28
floatfield f 2 2 0.5
floatmap f g add 1.5
floatsum g total
datashow total
# 8
```

## 10. Modules and rule images

### Modules

```syntax
module NAME
import FILE
export NAME_LIST
private NAME_LIST
```

module affects subsequent structural symbols in the current source file
until another module declaration; module global resets qualification. Unqualified symbols are prefixed with
NAME. A symbol containing a dot is already qualified; bare numeric atoms,
negative numeric tokens and the special protocol names in §14 are not
qualified. In Compute's first argument and Bool's child, built-in
operation/Boolean literal names also remain global. Captures and named
slots, batches, tasks and DataBank names are **not** module-local.

import loads a trusted source file once by canonical path, relative to the
importing file's directory. It shares the controller runtime and executes
instructions in place. It has its own module state and autobatch flag.
Import is not governed by --allow-files; it is trusted program source.
Cycles error, active import depth ≤32, loaded files ≤256. No import alias or namespace object exists; use module global to leave a module.

export and private require a preceding module declaration, and accept
unqualified local names. External access defaults public until an export
allowlist is installed. private denies individual external symbols;
same-module use remains permitted. Visibility is checked on parsed
symbol references, not on already constructed terms or execution of
existing rules, so this is not a security boundary. Declare before use.

Example, two files:

```text
# math.exa
module Math
export Double
rule Double($x) => Compute(add,$x,$x)
```

```text
# main.exa (same directory)
import "math.exa"
intrinsics on
run Math.Double(I64.21)
# I64.42
```

### Rule images

```syntax
saveimage FILE
loadimage FILE [mode]
sandboxrun FILE VALUE into SLOT
```

All require file capability. saveimage serializes the currently registered
ordered rule set with symbolic bytecode verification data; it does not
save slots, task state, banks, module visibility or machine code. Version EXA-IR-2 records intrinsic mode; EXA-IR-1 remains readable with mode off. loadimage validates the full image in a temporary engine
then appends its rules in order to the active engine; existing rules
remain earlier. By default loadimage preserves the caller mode; optional mode restores the image mode. Limits: file ≤1,000,000 bytes, load ≤10,000 rules. Loading
may wake previously unmatched tasks. Loading is not a module import.

sandboxrun loads rules into a separate compiled engine, then normalizes
a ground input term there (including @slot references, but no captures). Limits:
10,000 isolated nodes, 1,000 successful rewrites, transfer depth ≤128.
Only the resulting term is imported into SLOT, not rules or state.
The isolated engine uses the saved intrinsic mode independent of the caller. This is isolation
for pure rules, not a general sandbox for native shared libraries.

## 11. Host, files, adapters and export

CLI invocation:

```text
exa --run SOURCE [--allow-files ROOT] [--allow-loopback PORT]
               [--allow-tcp ADDRESS PORT] [--adapter NAME PATH] ...
exa --adaptive SOURCE [same options]
exa --native SOURCE [same options]
exa --bytecode SOURCE [same options]
exa --interpret SOURCE [same options]
exa --test
exa [BENCHMARK_COUNT]
```

--run/--adaptive select the adaptive backend; --native uses generated
native rule code when eligible; --bytecode uses portable compiled rules;
--interpret is the reference interpreter. These modes are meant to retain
ordered rule semantics. The final form runs regression tests and
benchmarks (default 1,000,000 transitions; explicit 1–20,000,000).
SOURCE and flag arguments are shell arguments, not EXA source literals.

File commands require a granted, existing root directory; paths inside
source are quoted and relative, canonicalized within the root. Output
overwrites regular files. Limit 1,000,000 bytes per file. This is a
capability check, not an OS sandbox against filesystem races. Import of
trusted source is separate.

```syntax
fileload FILE DST
filesave BUFFER FILE
hostcall ADAPTER BUFFER DST
asyncread JOB FILE
asyncwrite JOB BUFFER FILE
asynccall JOB ADAPTER BUFFER
asyncnetwork JOB BUFFER
hostpoll JOB DST
hostwait JOB DST
clock DST
wav SRC DST RATE CHANNELS
ppm SRC DST WIDTH HEIGHT
```

fileload writes a DataBank buffer; filesave reads one. hostcall invokes a
registered buffer adapter synchronously; reverse is built in. Additional
trusted native libraries require --adapter NAME PATH and the exported
exa_adapter_call ABI (exa_adapter.h); scripts cannot register libraries.
Host callbacks run with host privileges and async callbacks must be
thread-safe. Inputs and outputs ≤1,000,000 bytes.

Async operations enqueue named jobs (up to 16 outstanding); hostpoll
returns pending or consumes a completed result into a DataBank buffer;
hostwait waits for and consumes it. Errors from host work are surfaced
on retrieval. asyncwrite returns an empty buffer on success.
asyncnetwork sends a buffer to the host-selected numeric IPv4 endpoint
(--allow-loopback or --allow-tcp, port 1–65535), half-closes and receives
until EOF using bounded payloads/socket timeouts. It is raw TCP, not
HTTP/TLS, and source cannot choose a destination. clock returns monotonic
host milliseconds as DataBank int (not Unix epoch).

wav encodes little-endian PCM16: rate 8,000–192,000, channels 1–2, raw
byte count divisible by channels×2, max raw bytes 999,956. ppm encodes
RGB8: positive width/height ≤1000, area ≤333,300, raw length exactly
width×height×3. Outputs are DataBank buffers, not playback/display.

```exa
data raw = buffer "abc"
hostcall reverse raw reversed
datashow reversed
# buffer bytes=3
```

### Offline export and GPU interfaces

```syntax
emitcpp FILE
emitwasm FILE
emitgpu ARITH FILE
emitgpurules FILE
gpuarena FILE
gpuroot SLOT
```

All output-file commands require file capability. emitcpp exports a
standalone C++17 **term runner** using registered rules. emitwasm
produces a wasm32 module with an immutable-arena host ABI, symbol table
and rule functions (≤1000 rules), runnable with wasm_host.js:
`node wasm_host.js program.wasm 'Transform(A)'`. Both exports include
the current intrinsic mode and support Gate/Compute in their term runners.
They do not export the controller's slots, source commands, task
scheduler, channels, Flow, Field operations or host effects. Generated
runners have fixed normalization bounds. Packed scalar inputs are canonicalized by both exported runners, including decimal exponents and subnormals. Rare JS/C++ floating formatting differences may remain; cross-runner arithmetic tests cover representative values. Native generated code requires a supported platform.

emitgpu writes an f32 WGSL elementwise arithmetic shader; it is not a
conversion of a CPU f64 Field into GPU memory. emitgpurules writes a
single-root structural match/build shader, limited to 256 rules and
256 builds per replacement, with intrinsics disabled. gpuarena exports
a snapshot of the arena as five little-endian uint32 words per node;
gpuroot prints the current handle for SLOT. Use matching layout, rules,
and root snapshot; handles are not stable across reclamation.
GPU outputs may require CPU fallback; the CLI does not launch a GPU.
Physical ARM64/GPU/device execution is not verified by this manual.

## 12. Inspection and replay

```syntax
policy
policyreset
profile
analyze
disasm
frontierdot FILE
recordtraces ON_OFF
tracecompile VALUE
tracecode VALUE
journal NAME VALUE N
replay NAME
auditstart
auditverify
auditstop
taperecord
tapesave FILE
tapeload FILE
tapeverify
tapestop
```

policy prints adaptive counters/choices, or reports explicit backend;
policyreset resets adaptive observations. profile prints arena, trace
and scheduler counters; analyze counts rules and certain exact-pattern
shadowing cases (not a proof of all unreachable rules). disasm prints
compiled match/build IR, not native machine instructions. frontierdot
exports the task/dependency graph to a DOT file (file capability).

recordtraces opts into observed traces; tracecompile requests a
provably safe trace for VALUE and reports steps or no safe trace.
tracecode prints native machine-code bytes if available. They do not
execute a named slot. Intrinsics disable trace specialization. These
optimizations do not modify the documented logical reduction order.

journal records up to N nested steps (0–1000) plus initial value and
rule revision, prints the trace and normal-form/budget-boundary status;
replay re-executes and compares that record, prints confirmed/mismatch,
errors if rules or intrinsic mode changed. Journal is not host replay.
auditstart captures slot baseline and records publications;
auditverify checks continuity and the current state, prints confirmed
or mismatch plus event count; auditstop clears the audit. Maximum
10,000 journaled publication events (overflow reports mismatch).

taperecord starts a new replay tape; tapesave writes it while recording;
tapeload reads a tape and enters replay; tapeverify reports complete
only if all recorded events were consumed; tapestop clears the tape.
Files require capability. Tape records clock, async submissions and
observed results, and checks pump counters; replay suppresses async
host work and supplies captured results. It does not intercept
synchronous file/adapter operations or record arbitrary thread
interleavings. Tapes have bounded size; not a complete VM snapshot.

## 13. Context matrix and error behavior

### What evaluates where

| Context | Values accepted | Evaluation |
| --- | --- | --- |
| slot, set, batch construction/push, channel send, modemit/store | raw VALUE / corresponding packet | no rewrite |
| run, resolve, reduce, branchrun | structural term | full nested normalization |
| step, journal | structural term | one nested rewrite per step |
| apply, applymany, batchapply, batchchain, pipeline, modmemo, modwork, Worker route | structural slot/batch as specified | one root rewrite per item per round |
| flowrun | slot inputs + structural tags | one root rewrite per derived node |
| fold | batch + seed | one root rewrite per item in order; no-match errors |
| exchange, task turn | structural slot values | one root rewrite, validated commit shape |
| route, until, assert | structural VALUE and pattern | normalize subject then structural match |
| expect, depth, search | raw structural data/pattern | structural match; no general normalization |
| depth/search expand | structural protocol roots | one root rewrite |
| Rank, Check | structural protocol roots | one root rewrite, then normalize result in intrinsic mode |
| field*, float*, dataop | DataBank objects | declared typed operation, not rewrite rules |
| Banker or Porter route | term, batch, or DataBank ref | store/transfer, no rewrite |

All command syntax is controller source, not a term language: a rule RHS
cannot invoke a command like `send`, `resolve`, `pipeline`, `dataop`
or `spawn`. It may construct symbols with those names, but they have
no controller effect. A scheduler directive only has special meaning in
a Commit; ordinary Done and Yield terms elsewhere are just structures.
Blocks permit controller commands and rule declarations, not embedded
commands inside patterns/values. A rules block permits only rewrites.
@ references work wherever VALUE is specified, not GROUND or PATTERN.
The controller has no general embedded function calls, exceptions,
catch, break, continue, or user-defined source commands in 1.4.1.

### Errors, budgets and publication

An unhandled command error is printed with file and line to stderr and the
CLI exits nonzero, stopping remaining commands. Parse/lex errors may
occur before execution; arguments of unselected control blocks are not
executed/validated. There is no script-level catch. An unmatched rule is
not itself an error except in contexts that require a match (e.g. fold,
Rank). Tasks can fault independently and are inspectable with task/tasks.

A normalization call may perform up to the requested number of rewrites, then probes whether another rewrite is necessary. If another rewrite would exceed its budget, `rewrite budget exhausted` is thrown;
run prints **no final term**, and resolve/reduce/branchrun do not publish
a partial normal form. E.g. this fails:

```text
rule Forever => Forever
run Forever within 10
# stderr: ... rewrite budget exhausted
```

There is no automatic rollback of the entire script. Instructions
completed before the failing command retain their effects until
process exit; file writes/host effects may persist afterward. Temporary
arena allocations, cache/inspection counters, scheduler bookkeeping
and symbols may remain after a failed calculation. They are not
transactional; unreachable non-atom nodes can be collected if the host
continues. A failed until leaves prior successful iterations published.
The plain CLI exits, so these transient controller states do not survive
as an interactive session.

Logical publication guarantees:
- resolve/reduce/branchrun compute before storing, and arithmetic Field
  operations construct/validate results before replacing destination.
- Branch merge validates read versions and commits changed slots together.
  Conflict retains branch, prints conflict rather than throwing.
- Validated exchange, task Commit, applymany and channel receive publish
  their logical slot sets together; exceptions from external observers or
  host allocation failure after publication are not a general rollback
  guarantee.
- pipelinepump publishes all destinations of its selected wave after
  validation; a failed wave retains queued work/destinations. Earlier
  waves and temporary arena work are not undone.
- Director deliveries, search pumps and ordinary sequential commands
  are not batch transactions across all earlier work. Failed host writes
  may affect the external file. Normal statuses (full, empty, pending,
  conflict, no match, exhausted, cancelled) are not fatal errors.

## 14. Names and reserved vocabulary

EXA does **not** have a global reserved-word lexer for commands.
Command names are interpreted only in statement-head position. For
example, `slot run = Sub(R)` is syntactically valid, and Sub and R
are ordinary case-sensitive symbols. `rule Sub($x) => R($x)` works.
The same spelling can be a slot, task, batch, rule tag, DataBank name,
or event topic (in their respective namespaces).
Do not infer a keyword collision from capitalized Sub, R, or Add.

The complete command-head vocabulary (171 commands and five block
heads; otherwise is a suffix, not a standalone command):

```text
analyze apply applymany assert asynccall asyncnetwork asyncread asyncwrite
auditstart auditstop auditverify autobatch batch batchapply batchchain
batchdrop batchget batchpush batchpushslot batchrepeat batchset batchshow
batchsize batchstats branch branchrun branchset branchshow cancel channel
clock collect collectminor data datacopy datadrop datalimit dataop datashow
datatoslot depth depthslot disasm discard emitcpp emitgpu emitgpurules
emitwasm exchange expect export field fieldconvolve fieldget fieldmap
fieldmatmul fieldregion fieldset fieldstencil fieldsum fieldzip fileload
filesave floatconvolve floatfield floatget floatmap floatmatmul floatregion
floatset floatstencil floatsum floatzip flowclear flowinput flownode flowrun
flowshow fold forget frontier frontierdot gpuarena gpuroot groupcancel
groupdone hash hostcall hostpoll hostwait import intern intrinsics join
journal loadimage memorylimit merge modcancel modcopy moddrop modemit
modifiers modload modmemo modpump modroute modstats modstore modtrim module
modwork pin pipeline pipelinecancel pipelinejobs pipelinepump pipelinequeue
policy policyreset ppm priority private profile program pulse pump record
recordget recordset recordtraces recv reduce region regionlimit release repeat
replay resolve route rule rules run sandboxrun saveimage search searchcancel
searchget searchpump searchrebase send set show slot slottodata spawn
speculation step tapeload taperecord tapesave tapestop tapeverify task
taskgroup tasks thread threadtransaction tracecode tracecompile transaction
unpin until wake wav workers
```
Argument-context keywords include when, is, within, into, on, from,
using, to, then, until, expand, levels, dfs, bfs, priority, unique,
constraint, prune, on/off, type/kind names (int, float, bool, string,
buffer, slot, batch, data), Modifier roles (worker, banker, porter,
director), and operation names from the tables. They are contextual,
not forbidden as names.

### Special global structural tags

These exact names bypass module qualification, and several participate
in controller protocols:

```text
Resume Commit ResumeTxn CommitTxn TxnCons TxnNil
Yield Wait After Done Fork Join Joined JoinFailed
World Expand Branch Rank Pulse Count Compute Int Float Bool Gate Check True False
```

Compute and Gate are opt-in intrinsics; user rules still win.
I64., F64., B1. are reserved scalar prefixes everywhere, not general module names. Text. and Bytes. are the bridge encoding prefixes. Check/True/False are now also exempt from module qualification. When used as
protocol tags, retain their specified arity and shape; when used simply
as ordinary terms they otherwise have ordinary structural behavior.

For portable programs, use distinct descriptive names for commands,
module symbols, and protocol tags even though contextual reuse is legal.
See the tested reference examples and [TUTORIAL.md](TUTORIAL.md) for
a progressive introduction.

## Release verification

1.4.1: 329 native, 329 simulated Win64 ABI, 321 native-disabled checks;
50 integration, 73 language, 23 reference and eight dedicated semantic
checks passed. Run reference_check.py and integration141.py with the
path to the executable to reproduce the new checks. See
[SEMANTICS141.md](SEMANTICS141.md) for migration notes and test boundaries.

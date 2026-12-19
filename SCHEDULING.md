# Frontier: continuation-driven scheduling for EXA

> v0.5 extends this v0.4 cooperative model with [Strands and Depth](CONCURRENCY_DEPTH.md). Statements below about absence of OS threads describe the original scheduler.

## Core idea

EXA does not suspend a machine stack or save an instruction pointer. A coroutine is a named **continuation structure** and an ordered list of system-slot addresses. The controller constructs a virtual Resume record from those inputs. An ordinary EXA rule either produces a valid Commit record, or has no match.

A nonmatching turn is an implicit suspension. It changes neither slot nor continuation. The scheduler registers the task on its declared slots' waiter frontier. An actual structural state publication wakes only affected parked continuations; no task has to repeatedly poll a condition. Every successful turn atomically publishes the next continuation and any slot replacements with respect to other scheduled turns.

This does not add arithmetic instructions or a second computational engine. Frontier's fixed host scheduling policy interprets a small set of continuation directives, while user-defined transformations determine the computation. The same interpreter, bytecode, projection and grouped native compilation execute Resume rules.

## Syntax

```text
rule Resume(Receive, Packet($x), $inbox) => Commit(Done($x), Empty, Cons($x, $inbox))
slot network = Empty
slot inbox = Nil
spawn receiver = Receive on network, inbox
pump 1
task receiver
slot network = Packet(Hello)
pump 1
task receiver
show inbox
```

The receiver first waits with continuation Receive. On publication of a packet it completes with result Hello; network becomes Empty and inbox becomes Cons(Hello, Nil).

`Resume(C,S1,...,Sn)` and `Commit(D,S1',...,Sn')` have the same arity, where n is 0–3. The replacement directive D must be one of:

| Directive | Effect |
| --- | --- |
| `Yield(next)` | Store next continuation; place task at tail of ready queue |
| `Wait(next)` | Commit slots, then park until one of its watched slots changes or task is manually woken |
| `After(ticks,next)` | Commit slots, sleep in logical time, then resume with next |
| `Done(result)` | Complete; preserve result as a rooted term |
| `Fork(parentNext,childStart)` | Commit slots; requeue parent and spawn a child inheriting its ordered slots |

Failure to match Resume is different from an explicit Wait: it retains the original continuation and performs no commit. The next publication or a potentially relevant newly registered Resume/wildcard rule can retry it. Wait intentionally requires a later slot publication or a manual wake. A task without slots may wait indefinitely until manually woken or an applicable rule is registered (only for unmatched waits). `Fork` generates a unique name of the form parent.N; the serial is controller-wide. Child and parent are separate continuations with shared declared systems, not private copies or OS threads.

| Host command | Behavior |
| --- | --- |
| `spawn NAME = TERM [on SLOT1, SLOT2, SLOT3]` | Register runnable coroutine; slots must exist and be distinct |
| `pump [BUDGET]` | Execute at most BUDGET attempted turns (default 1,000; maximum 1,000,000) |
| `task NAME` | Inspect state and continuation/result; includes due tick or fault message when applicable |
| `tasks` | Inspect all retained named tasks in creation order |
| `frontier` | Inspect logical clock, task counts, attempts, commits, wakes and watcher visits |
| `wake NAME` | Manually wake a waiting or sleeping task; other states unchanged |
| `cancel NAME` | Cancel a ready, waiting or sleeping task, dropping its continuation root |
| `forget NAME` | Drop terminal task metadata/result root and release the name |
| `collect` | Collect at a safe point, tracing slot roots and all retained coroutine terms |

The existing slot/apply/reduce/exchange commands publish through the same slot observer. Result ordering is deterministic under the single controller. The CLI is line-oriented, and existing rule files work unchanged except storage diagnostics may differ.

## Scheduling protocol and invariants

1. Spawn adds a task to the FIFO ready queue. Only a ready task is selected.
2. Before each attempted turn the logical tick increments; the controller projects its Resume record into an expected Commit record.
3. If no rule matches, add the task ID to the dependency index for each declared system slot. Neither state nor continuation changes.
4. If a rule matches, validate all replacement values and its continuation directive before publishing. The scheduler is single-threaded, so other tasks cannot see intermediate slot updates. Publishing all changed slots wakes subscribed parked tasks in creation-ID order, once per publication, even if multiple dependencies changed. A currently running task does not wake itself on its own commit.
5. Store the next continuation and enqueue, park, sleep, complete, or fork according to the directive. Ready tasks always return to the tail, so a continuously yielding task cannot monopolize a finite ready queue.
6. Timers are maintained in a min-heap by deadline then registration ticket. A delay is a decimal atom 0–1,000,000,000, measured from the current logical tick after the attempt. Zero delay yields immediately. If the queue is empty, the scheduler advances directly to the next timer deadline; no wall-time sleep/polling is required. Each eventual resumption still consumes one attempted-turn tick.
7. Stop when the attempt budget is exhausted or no ready task and no timer remain. Idle can mean blocked, not completed; inspect tasks for waiting continuations. A faulted task retains its previous continuation and error, and malformed directives fail before slot publication. Catastrophic resource failures (e.g. out-of-memory) are not guaranteed transaction rollback.

A publication is a structural value change, not a freshly allocated equivalent record. This prevents spurious wakes caused solely by different handles. All declared slots are both the transaction inputs and possible outputs: this is an explicit bounded dependency set, not hidden dynamic read-set discovery. Task cancellation is cooperative at turn boundaries; a single expensive rewrite is not preempted. The single-controller design avoids concurrent write races; it does not expose access control for untrusted rules or separate memory isolation.

Task IDs are stable and not recycled, so stale ready/timer entries cannot target newly created tasks. Forget frees the retained payload/name, but metadata slots remain allocated; the prototype permits 100,000 lifetime tasks per controller. Explicit collection is needed for long sequences of allocating turns. An embedding must not invoke the arena collector without including all coroutine roots (and any additional external roots). There is no automatic real-world clock, I/O loop, thread parallelism or implicit join; shared signal slots can express joining or channels.

## Why this form rather than conventional coroutines?

Three candidate mechanisms were considered:

- Stackful fibers: private suspended stacks and explicit transfers; general but duplicates a substrate that EXA's terms already provide.
- Explicit continuation/ready-only scheduling: inexpensive and fits the rule engine, but an unavailable guard needs explicit wake plumbing or polling.
- Dependency-indexed guarded continuations (chosen): no-match itself expresses waiting, declared structural state dependencies drive wakeups, and successful turns use the existing projected transaction/JIT path.

The mechanism combines established ideas rather than claiming a new universal model or world-first discovery. The close prior art is Haskell STM's retry, where an unsuccessful transaction can suspend until a previously read transactional variable changes (see [Control.Monad.STM](https://hackage-content.haskell.org/package/stm-2.5.1.0/docs/Control-Monad-STM.html) and [Composable Memory Transactions](https://cs.uwaterloo.ca/~Brecht/courses/702/Possible-Readings/transactional-memory/composable-mem-trans-ppopp-2005.pdf)). Frontier differs in the concrete EXA integration: a continuation and all declared slot state are matched as one structural rule, no-match is the blocking signal, and the output explicitly supplies both the next continuation and replacement slot roots. It is not general STM or a replacement for a modern native event loop; no novelty or performance superiority over all existing schedulers is claimed.

## Resource model and validation

Ready scheduling is deque-based, timers are heap-based, suspended tasks subscribe to up to three ordered-set indexes. Let P be parked tasks, D the number of slots declared by a task (<=3), and W the affected subscriber entries. The scan baseline checks O(P*D) dependency names per publication; the indexed frontier enumerates O(W) subscribers plus dedup/order maintenance and removal from remaining subscriptions (logarithmic set operations). A dense wake can cost more from index maintenance; the scheduler reports both workloads. Timer insertion is logarithmic in queued timers, and stale entries are discarded when reached. No per-wait polling or OS stack is required. The index, ready queue, timer heap and task metadata use additional memory, not accounted for by arena node bytes alone.

The benchmark creates 2,048 parked tasks and compares two variants of the same scheduler/controller and rules: a full scan of parked dependency sets vs an indexed frontier. Sparse workload publishes 256 distinct slots, each affecting one task; dense workload publishes one shared slot, waking all tasks. Seven measured runs after warmup, alternating order, report setup (including parking), event processing time, actual resumed turns, watcher visits and checksums. Native code, slot revalidation, scheduling and execution costs are included in the appropriate measured regions; no idle spin is timed. This is an event-routing comparison, not proof of speedup vs an optimized conventional event-driven runtime with its own subscriber index.

Exit criteria: equivalent results/checksums and turn order, no missed or duplicate wakes, no polling while idle, deterministic timer/yield behavior, preserved atomic publication and safe-point GC roots, plus fewer watcher visits for sparse changes. Dense performance is reported rather than hidden. The validation harness also exercises the native projected JIT while scheduling hundreds of turns. See RESULTS.txt for measured values.

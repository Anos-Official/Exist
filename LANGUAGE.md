# EXA Language Reference (1.4)
EXA is a structural transformation language. Program source consists of
ordered declarations and commands. It does not require a conventional
CPU instruction set, register names, or an entry-point function.

## Lexical and block syntax

Newlines or semicolons separate statements outside parentheses and
brackets. Comments begin with # outside strings. Quoted strings permit
escaped quotation marks, backslash, newline and tab using standard
backslash escapes. A physical line break in a string is invalid.
Multiline terms and batch lists are supported; an unfinished assignment
or rule arrow also continues onto the following line.

```text
source       = { statement };
statement    = command | program_block | rule_block | repeat_block | route_block | until_block;
route_block  = "route" value "is" pattern "{" { statement } "}" ["otherwise" "{" { statement } "}"];
until_block  = "until" value "is" pattern "within" unsigned_integer "{" { statement } "}";
program_block = "program" identifier "{" { statement } "}";
rule_block   = "rules" "{" { rewrite [separator] } "}";
repeat_block = "repeat" unsigned_integer "{" { statement } "}";
rewrite      = ["rule"] pattern ["when" guard {"," guard}] "=>" replacement;
pattern      = "$" name | symbol ["(" [pattern {"," pattern}] ")"];
replacement  = pattern;
value        = "@" slot_name | symbol ["(" [value {"," value}] ")"];
separator    = newline | ";";
```

The command-specific argument syntax is demonstrated below. Blocks are
grouping constructs, not lexical scopes. A repeat count is a nonnegative
literal; rule declarations inside repeat are repeated declarations.
Program blocks are top-level only. Braces and semicolons in quoted
strings are not punctuation. Source is bounded at 8 MiB, expanded
instructions at 100,000 and 32 MiB, block nesting at 16, term arity at four,
term source depth at 64, and distinct captures per pattern at 16.
A rule replacement cannot introduce unbound captures. @ references
are only permitted in ground values, not rule declarations or search patterns.

## Core commands

| Command | Effect |
| --- | --- |
| rule PATTERN => REPLACEMENT | Register ordered transformation |
| rule PATTERN when $a == $b => REPLACEMENT | Require equality |
| rule PATTERN when $a is TERM => REPLACEMENT | Require ground pattern |
| run VALUE [within N] | Fully reduce and print |
| resolve NAME = VALUE [within N] | Fully reduce and publish into a slot |
| assert VALUE is PATTERN | Assert a resolved value matches a pattern |
| route VALUE is PATTERN { ... } [otherwise { ... }] | Select a block by resolved structural match |
| until VALUE is PATTERN within N { ... } | Repeat until a resolved match, with iteration limit |
| step VALUE | One rewrite and print |
| slot NAME = VALUE | Set named structural value |
| set NAME = VALUE | Update existing slot |
| apply NAME | One root rewrite of slot |
| reduce NAME | Fully reduce slot |
| show NAME | Print slot |
| expect NAME == VALUE | Assert structural equality |
| exchange A B | Apply focused two-slot exchange |
| workers N | Set allowed worker width (1–8) |

## Collection and task commands

| Command | Effect |
| --- | --- |
| batch NAME = [VALUE, ...] | Create ordered collection |
| batchrepeat NAME = N VALUE | Repeat a value |
| batchapply SRC into DEST | Independent root rewrites |
| pipeline SRC into DEST | Coordinated Modifier batch execution |
| pipelinequeue NAME from SRC into DEST | Submit an immutable batch snapshot |
| pipelinepump [MAX_JOBS] | Progress a concurrent wave |
| pipelinejobs | Display pending pipelines |
| pipelinecancel NAME | Cancel a pending pipeline |
| batchpush NAME VALUE | Append |
| batchpushslot NAME SLOT | Append named value |
| batchsize NAME into SLOT | Store item count as I64 |
| batchget NAME INDEX into SLOT | Read item; INDEX is a literal or @slot resolving to I64 |
| batchset NAME INDEX = VALUE | Replace item without changing retained snapshots |
| batchshow NAME [LIMIT] | Display |
| batchdrop NAME | Release batch |
| spawn NAME = VALUE [on SLOTS] | Cooperative task |
| thread NAME = VALUE [on SLOTS] | Independent task |
| pump N | Advance task scheduler |
| depth VALUE until PATTERN [within N] [levels N] [expand] | Search |
| depthslot SLOT until PATTERN [=> TERM] | Search/edit named tree |

The existing typed Fields, Flow, Fold, channels, resumable search,
modules, rule images, device adapters and Modifier commands are retained.
See the feature reference documents and example .exa files for their
syntax. External operations still require explicit capabilities.

## Modifier coordination

See [MODIFIERS.md](MODIFIERS.md). `modstats` shows active instances,
created/retired counts, and per-instance activity. `modtrim` explicitly
retires idle units without deleting named storage or queued routes.

## Resolved structural control

See [GATES.md](GATES.md). Conditions are fully normalized before matching
the pattern; captures are local to the match and do not create variables
in the block. `until` checks before each iteration, including after the
last permitted iteration. The body is not a transaction. Loop limits are
0–100,000; a source file has a 1,000,000 dispatched-instruction limit.
The default normalization budget is 1,000; `resolve` and `run` accept
an explicit budget up to 1,000,000. Enable `intrinsics on` for typed
arithmetic and `Gate(CONDITION, YES, NO)`. Numeric comparisons are
eq, ne, lt, le, gt, ge; Boolean equality supports eq and ne.

## Previous release verification (1.3)

The release passed 292 native regression checks, 292 simulated Win64 ABI
checks, 284 native-disabled checks, 50 existing integration checks and
51 structured-language/example checks. These include running every tutorial
excerpt together, the structured program on all four backends, and rejection
of invalid source. Actual MSVC/Windows execution remains to be verified.
Run `python integration12.py PATH_TO_EXA` to reproduce the language checks.

## Release verification (1.4)

309 native, 309 simulated Win64 ABI, 301 native-disabled, 50 integration
and 64 language checks passed, including all 44 CMake-declared test
commands run directly and the complete tutorial. See GATES.md.

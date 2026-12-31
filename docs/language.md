# The flow language

A flow describes steps, their types and their rules. It has no variables, functions, loops or recursion: any other logic goes in a program of yours. Everything is checked on load, with line and column.

[Input](#the-input) · [Steps](#fields-of-a-step) · [Types](#types) · [Templates](#templates) · [`check`](#check-the-acceptance-rule) · [Routes](#several-steps) · [Lists](#lists-and-over) · [Calling flows](#calling-another-flow) · [Limits](#limits) · [Grammar](#grammar)

## A file

```flow
# A comment starts with # (outside strings).
flow name
input = text                                      # what one input is
text  tone = "Be brief."                          # a text shared by several prompts
type  line = { name: string, amount: number }     # a type with a name

step first
  field = value
  ...

step second
  ...
```

The three lines after the name are optional. Steps run in order, unless a [route](#next-where-to-go) says otherwise.

- **Texts** go in `"…"`, in one line, with `\"`, `\\`, `\n` and `\t`; or in `"""…"""`, in several, where the backslash means nothing special.
- **Names** have letters without accents, digits and `_`, and do not start with a digit. A step cannot be called `input`, `item`, `end`, `reject`, `step` or `flow`, nor a field `and`, `or`, `not`, `true`, `false`, `abs`, `len`, `item` or `split`.

## The input

`rudo run <flow> <file>` turns the file into **inputs**, and the whole flow runs once for each. The line `input = …`, before the first step, says what one input is.

| What you have | Write | One input is |
|---|---|---|
| Documents, one per file: letters, invoices | `input = text` (or nothing) | the whole file |
| A list, one thing per line | `input = lines` | each line that is not empty |
| Notes separated by blank lines | `input = paragraphs` | each block |
| A CSV file: a spreadsheet, a bank statement | `input = csv` | each row |
| Records in JSON Lines | `input = jsonl` | each line |
| Several values with a name, from a form or another program | `input = { topic: string, level: number }` | [an object with those fields](#inputs-with-fields) |
| Anything else | `input = exec "program"` | [what your program says](#an-input-program) |

A step gets the input by writing `{input}` in its prompt. If it does not, it does not see it.

For example, with this `movements.csv`:

```text
date;concept;amount
03/10/2026;CARD 4532 CORNER BAKERY;-4,20
04/10/2026;CITY BUS TOP-UP;-10,00
```

```flow
flow classify
input = csv

step read
  model  = "small"
  prompt = """
Say the category of this bank movement.

{input}
"""
  output = { category: enum("food", "transport", "other") }
```

the flow runs twice, and the first time the model reads:

```text
Say the category of this bank movement.

date: 03/10/2026
concept: CARD 4532 CORNER BAKERY
amount: -4,20
```

`rudo doctor classify` says what a flow takes and how to run it.

- **A folder** is all its files, without subfolders or hidden files. **`-`** is stdin.
- **Files must be UTF-8.** A CSV that Excel saved as ANSI has to be saved again.
- **`csv`:** the first row names the columns. The separator is a comma, a semicolon or a tab: the one that row uses most.
- **`jsonl`:** if the object has a `text` field, the model gets only that.
- **A wrong row or line** is rejected with its reason, and the others go on. If none is right, the run stops.
- **The `id` of an input** is the name of the file, or `file#1`, `file#2`… To choose it, add a column or a field called `id`.
- `rudo test` divides nothing: the `input` of each case is already one.

### Inputs with fields

When the input is several values, declare them like an [`output`](#types):

```flow
flow lesson
input = { topic: string, level: enum("A1", "A2", "B1"), minutes: number, notes: list(string, 8) }

step write
  model  = "small"
  prompt = "Write a dialogue about {input.topic}, level {input.level}…"
  ...
```

Each input is then a JSON object with all those fields; a file has one, or one per line:

```json
{"topic": "travel", "level": "A2", "minutes": 3, "notes": ["use the past", "two people"]}
```

- `{input.topic}` goes in templates, and `input.topic` in `check`, routes, `over`, `args` and [data](#json-data). `{input}` is the whole object.
- If a field is missing, unknown or of another type, the input is rejected without calling the model.

### An input program

With `input = exec "movements"`, that [program](projects.md#programs) gets the file through stdin and answers with the inputs, each one a text or `{"id", "text"}`. Use it for any other format, or to keep only what the model needs:

```python
import csv, json, sys
sys.stdin.reconfigure(encoding="utf-8-sig")
rows = csv.DictReader(sys.stdin, delimiter=";")
print(json.dumps({"inputs": [row["concept"] for row in rows]}))
```

## Fields of a step

There are three kinds of step: **model** (`model`), **program** (`exec`) and **flow** (`flow`).

| Field | Steps | Required | Default | What it is |
|---|---|---|---|---|
| `model` | model | yes | | A name of [`models`](projects.md#rudojson) in `rudo.json`, or a model of Ollama |
| `prompt` | model | yes | | Instructions; see [templates](#templates) |
| `exec` | program | yes | | Name of a program of [`rudo.json`](projects.md#programs) |
| `effects` | program | yes | | [`pure`, `idempotent` or `once`](projects.md#effects) |
| `args` | program | no | none | List of arguments: texts, numbers or `step.field` of type `enum`, `number` or `bool`. |
| `stdin` | program | no | empty | Template, or [JSON data](#json-data), sent through the standard input |
| `timeout` | program | no | that of `rudo.json` | Seconds, from 1 to 1800 |
| `flow` | flow | yes | | Name of [another flow](#calling-another-flow) of the same folder |
| `input` | flow | no | `"{input}"`, or `"{item}"` with `over` | The input of that flow: a template, or [JSON data](#json-data) if it declares fields |
| `output` | model, program | yes | | Fields it returns and their type |
| `check` | all | no | none; `doctor` may warn | Rule its output must comply with |
| `retry` | model, program | no | 0 | Retries after the first attempt |
| `ctx` | model | no | 4096 | Context tokens (input and output together) |
| `max_out` | model | no | 512 | Maximum tokens of the response |
| `temperature` | model | no | 0 | From 0 to 2. Raise it for steps that invent, not for those that extract |
| `fallback_model` | model | no | none | Model to try when the retries run out |
| `context` | model | no | none | Name of a [context](projects.md#contexts): its files go in front of the prompt |
| `over` | all | no | a single item | The step runs [once per item](#lists-and-over) |
| `on_reject` | all | no | reject the input | Where to go if this step is rejected |
| `next` | all | no | the following step | Where to go at the end |

## Types

`output = { field: type, ... }`

| Type | Example | Notes |
|---|---|---|
| `string` | `supplier: string` | Free text. It **cannot** go in the arguments of a program (only through stdin) |
| `number` | `total: number` | Decimal, with a dot |
| `bool` | `urgent: bool` | `true` / `false` |
| `enum("a","b")` | `zone: enum("mainland","islands")` | Only one of those values |
| `list(T, N)` | `parts: list(string, 24)` | At most `N` items (1 to 64) of one of the types above, or objects |
| `{ … }` in a list | `lines: list({ name: string, amount: number }, 20)` | Each item is an object with plain fields |

`type line = { … }` at the top gives a name to a type, to use it in several steps: `list(line, 20)`. It also works with an `enum` or a `list`.

The engine is required to answer with that shape, and rudo validates it again. **An `enum` is the best protection against free answers.** A list of objects is hard for a small model: keep it short, or read the texts first and then each one with [`over`](#lists-and-over), and [measure](testing.md) both.

## Templates

`prompt`, `stdin` and the `input` of a flow step are templates:

- `{input}`: the text of the input.
- `{step.field}`: a field of an earlier step. Numbers are written in their shortest form (`100`, `1234.56`). A list goes with **one item per line** (a line break inside an item becomes a space, so there are always as many lines as items); objects, as JSON.
- `{a.field | b.field}`: that of whichever step ran ([joining branches](#joining-branches)).
- `{item}` and `{item.field}`: the current item, only in a step with `over`.
- `{name}`: a text declared with `text name = "…"`.
- `{{` and `}}`: literal braces.

A prompt without any reference is an error. **What is inserted is not interpreted again:** a document that contains `{extract.total}` injects nothing.

With a 4B model, ask for one small thing per step, list the allowed values, and tell it to **copy, not compute**.

## JSON data

A program can get several values as one JSON object:

```flow
step build
  exec    = "build"
  stdin   = { write.title, lines: polish.lines, level: input.level, draft: false }
  effects = pure
  output  = { page: string }
```

```json
{"title": "…", "lines": ["…", "…"], "level": "A1", "draft": false}
```

The value of a field is a reference (`step.field`, `a.field | b.field`, `input`, `input.field`, `item`, `item.field`), a quoted text, a number, `true` or `false`. `write.title` alone is short for `title: write.title`.

## `check`: the acceptance rule

An expression over the fields of the step (without a prefix) and those of earlier steps (`step.field`):

| Element | Operators |
|---|---|
| Arithmetic | `+ - * /`, parentheses, `-x` |
| Comparison | `< <= > >= == !=` (they do not chain: `a < b < c` is an error). Lists cannot be compared, only their `len` |
| Logic | `and`, `or`, `not` |
| Functions | `abs(x)`, `len(text)` (characters, not bytes), `len(list)` (number of items) |
| Literals | numbers, `"texts"`, `true`, `false` |

```flow
check = abs(base + vat - total) < 0.01          # the sum adds up
check = not (category == "other" and urgent)    # an inconsistent combination
check = len(summary) > 10 and len(summary) < 300
check = abs(extract.base + vat - total) < 0.01  # a field of its own and one of an earlier step
```

Types are checked on load: `supplier > 3` is an error of `doctor`. A division by zero is a failed check.

A response that breaks its types or its `check` is **retried**, up to `retry` times, telling the model what failed. Then it is **rejected**.

**Give the model a way out.** Told that its answer breaks a rule, it may change a figure just to satisfy it. If a value can be missing, say what to answer then (`0 if it gives none`), and leave `retry` at 0 when the rule judges the document, not the reading.

## Several steps

### What a step sees

`{input}`; its own fields, in `check`, `when` and `match`; and `step.field` of the steps that **always run before it**, whatever the path. If some path skips that step, or arrives through an `on_reject`, the reference is an error on validation.

The **final response** of the input is the union of the outputs of the steps that ran. If two have a field with the same name, the last one wins.

### `next`: where to go

| Form | Effect |
|---|---|
| `next = other_step` | Jumps to that step |
| `next = end` | Ends the input as accepted |
| `next = reject "reason"` | Ends the input as rejected, with that reason |
| `next = match field { "a" -> x, true -> y, else -> z }` | Chooses by an `enum` or `bool` |
| `next = when expr -> x  when expr -> y  else -> z` | Conditions in order, always with `else` |

- **Only forward.** An earlier target, or the step itself, is an error.
- Every step must be reachable by some route.
- A `match` must cover every value or have an `else`.

### Joining branches

After a `match`, `|` takes the value of whichever branch ran:

```flow
step close
  model  = "small"
  prompt = "Write one sentence saying that the total is {invoice.total | receipt.total}."
  output = { sentence: string }
  check  = len(sentence) > 10
```

They must have the same type, and `doctor` checks that every path has one. It works in templates, expressions, `args`, `over` and `match`.

### `on_reject` and `fallback_model`

When the retries run out, `fallback_model = "other"` repeats the step with another model. If it is still rejected, `on_reject = step` jumps to another step instead of rejecting the input. `on_reject = reject "reason"` changes the reason.

## Lists and `over`

The only way to repeat a step, always with a maximum written in the flow.

```flow
step look
  model  = "small"
  over   = split(input, 1500, 32)              # the text, in chunks of 1500 bytes; at most 32
  prompt = "What is the deadline in days? If it does not appear, 0.\n\n{item}"
  output = { days: number }                    # what ONE chunk gives
  check  = days >= 0                           # applied to each chunk

step merge
  exec    = "merge"
  stdin   = "{look.days}"                      # now `look.days` is a list: one number per line
  effects = pure
  output  = { deadline: number }
```

| Form | Goes through |
|---|---|
| `over = step.field` | The items of a list produced by an earlier step |
| `over = step` | The items of another step with `over`: `{item.field}` is each of its fields |
| `over = split(text, bytes, max)` | The chunks of a text: `input` or a `string` field of an earlier step |

`split` cuts by paragraphs; if one does not fit, by lines and sentences; it never breaks a character, and joining the chunks gives the original text. `bytes` goes from 200 to 32000 and `max` from 1 to 64. **With more than `max` chunks, the input is rejected.**

- **In the step, `output` and `check` describe one item.** `item` and `item.field` are available in the `check`.
- **Later steps see lists.** Each field `x` is published as `step.x`, a list. In the `next` of the step itself, too.
- **All or nothing.** If an item is rejected (after its `retry`), the whole step is, with the reason "item 3 of 11: …".
- **An empty list** does not call the model and publishes empty lists.
- **A list cannot go in the `args`** of a program (only through `stdin`) nor decide a `match`. A step with `over` cannot produce a list per item nor be `effects = once`.
- If the run is interrupted halfway, the step starts again; when it calls a flow, only from the item it was on.

## Calling another flow

```flow
step label
  flow  = "classify"         # classify.flow, in the same folder
  over  = read.lines
  input = "{item.name}"
```

The other flow runs with `input` as its text. Its fields are then used as those of any other step (`label.kind`): those it **always** gives, whatever its path.

- If it rejects its input, the step is rejected, with its reason.
- With `over`, the lists of the called flow stay inside it: only its other fields are published, each one as a list.
- A flow cannot end up calling itself.
- If it declares [fields](#inputs-with-fields), write them: `input = { topic: read.topic, level: "A1" }`. Otherwise it gets one text, and its own `input = …` is ignored.
- `rudo explain` shows its steps inside this one, as `<input>/<step>`.

Each flow can have its own cases, so a piece is measured once and used in several places.

## Limits

| What | Limit |
|---|---|
| Steps per file | 32 |
| Calls per input (worst path, models and programs) | 256 |
| Items of a list | 64 |
| Arguments of a program | 32, of up to 4096 bytes each |
| Depth of expressions and of JSON | 64 |

`doctor` shows the maximum of yours: `at most 3 model calls and 1 program call per input`. Each number is that of its own worst path.

## Context budget

Ollama cuts a prompt that does not fit, without saying so. rudo does not send it: it estimates the prompt (bytes ÷ 3), and rejects the input unless `estimate + max_out ≤ ctx`. A text with many digits or symbols can take more tokens than estimated: leave it some room.

The seed is fixed, so repeating a run usually gives the same result, even with `temperature`; the engine does not guarantee it. For another version, `--seed <n>`.

## Grammar

```ebnf
file      = "flow" IDENT { flowfield } step { step } ;
flowfield = "input" "=" ( "text" | "lines" | "paragraphs" | "jsonl" | "csv" | "exec" STRING | object )
          | "text" IDENT "=" ( STRING | TEXT )
          | "type" IDENT "=" type ;
step      = "step" IDENT { field } ;
field     = IDENT "=" value ;                    (* which value depends on the field *)

value     = STRING | TEXT | NUMBER | object | expr | route | args | over | effects | target | data ;
object    = "{" IDENT ":" type { "," IDENT ":" type } "}" ;
type      = "string" | "number" | "bool" | "enum" "(" STRING { "," STRING } ")"
          | "list" "(" ( type | object ) "," INT ")" | object | IDENT ;
data      = "{" datum { "," datum } "}" ;        datum = IDENT ":" ( REF | STRING | TEXT | [ "-" ] NUMBER | "true" | "false" ) | NAME ;
effects   = "pure" | "idempotent" | "once" ;
args      = "[" [ arg { "," arg } ] "]" ;        arg = STRING | [ "-" ] NUMBER | REF ;
over      = REF | IDENT | "split" "(" REF "," INT "," INT ")" ;

route     = target
          | "match" REF "{" arm { [ "," ] arm } [ "," ] "}"      arm = ( STRING | "true" | "false" | "else" ) "->" target
          | "when" expr "->" target { "when" expr "->" target } "else" "->" target ;
target    = IDENT | "end" | "reject" STRING ;

REF       = NAME { "|" NAME } ;                  NAME = IDENT [ "." IDENT ] ;

expr      = and { "or" and } ;
and       = not { "and" not } ;
not       = "not" not | cmp ;
cmp       = sum [ ( "<" | "<=" | ">" | ">=" | "==" | "!=" ) sum ] ;
sum       = mul { ( "+" | "-" ) mul } ;
mul       = unary { ( "*" | "/" ) unary } ;
unary     = "-" unary | primary ;
primary   = NUMBER | STRING | "true" | "false" | REF
          | ( "abs" | "len" ) "(" expr ")" | "(" expr ")" ;
```

`TEXT` is multi-line text between `"""`. A name with a dot (`extract.total`) is a single word.

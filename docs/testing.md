# Testing

```sh
rudo test                                  # every flow of the project that has cases
rudo test extract --min-acc 0.9            # one flow; fails below 90 %
rudo test invoices.flow cases.jsonl        # any flow with any cases
```

## Cases

One per line, in `tests/<flow>.jsonl`:

```json
{"id": "a", "input": "some text", "expect": {"total": 121}}
{"id": "b", "input_file": "../inputs/b.txt", "expect_reject": true}
{"id": "c", "input": "Summarize this complaint…"}
{"id": "d", "step": "add", "given": {"extract.base": 100, "extract.vat": 21}, "expect": {"total": 121}}
```

| Field | Meaning |
|---|---|
| `expect` | The fields with one right answer. `"step.field"` looks at the output of one step |
| `expect_reject` | The flow must reject this input |
| neither | There is no single right answer: it is shown for you to read, and not scored |
| `step`, `given` | Runs only that step, as if the earlier ones had produced `given`. Counted apart |

## Results

| Result | Meaning |
|---|---|
| `correct` | Accepted with the expected values, or rejected as it should be |
| `wrong` | Accepted with some other value. The worst one: in real use, nobody would notice |
| `rejected` | A `check` or a route set it aside |
| `unscored` | There was nothing to compare with |

Accuracy is `correct` divided by the cases that can be scored, with its 95 % confidence interval. Numbers match within 0.01; texts, without the spaces around them.

Each measurement is added to `results/measurements.jsonl` and compared with the previous one of that flow. An interrupted test starts again.

A flow with a step `effects = once` needs `--allow-once`, because it would run once per case, with its real effects.

## Comparing models

```sh
rudo test extract --model small=qwen3:4b-instruct --model small=gemma3:4b
```

Runs the same cases with each model and applies an exact sign test, because with few cases a difference is often luck. `small` is a name of `rudo.json`.

`rudo compare results/measurements.jsonl A B` does the same with stored measurements: two flows (`extract extract2`) or two models (`extract@qwen3:4b-instruct extract@gemma3:4b`).

## Without a model

```sh
rudo test extract --record      # stores the responses in tests/recordings/
rudo test extract --replay      # uses them: no model, milliseconds
```

This checks, on any computer, that a change in a `check`, a route or a program breaks nothing. A recording only answers the same prompts: after changing a prompt or a model, record again.

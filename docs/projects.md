# Projects

`rudo new shop` creates one:

```text
shop/
  rudo.json              models, programs and contexts
  flows/extract.flow     one file per flow
  tests/extract.jsonl    its cases, with the same name
  programs/  contexts/   what the flows use
  inputs/                data to try them with
  results/               what `run` and `test` write
```

Inside a project, from any of its folders, a flow is called by its name: `extract` is `flows/extract.flow`, and `billing/extract` is `flows/billing/extract.flow`. A file also works, with or without a project: `rudo run invoices.flow inputs/`.

Every path is relative to `rudo.json`, so a project moves by copying its folder. `rudo doctor` says what the new computer lacks. `rudo doctor --static` looks only at the files: use it in an editor or in CI.

## `rudo.json`

```json
{
  "name": "shop",
  "version": "0.1.0",
  "rudo": ">=0.9",
  "models": { "small": "qwen3:4b-instruct" },
  "model_timeout": 600,
  "programs": {
    "rate":  { "path": "programs/rate.py" },
    "clean": { "path": "programs/clean", "timeout": 10 }
  },
  "contexts": { "rules": "contexts/rules" }
}
```

| Key | Meaning |
|---|---|
| `name`, `version` | Those of your project, for information |
| `rudo` | The oldest version of rudo that can run it |
| `models` | Names for models. `--model small=gemma3:4b` changes one for a single run |
| `model_timeout` | Seconds for a call to the model: 300 by default, up to 86400. Also `--model-timeout` |
| `programs` | The [programs](#programs) that flows can run |
| `contexts` | The [folders of text](#contexts) that flows can put before a prompt |

Every key is optional, and an unknown one is an error.

## Programs

A program receives arguments, stdin or both, and writes **one JSON object** to stdout. It runs in a new temporary folder, without environment variables.

| Field | Default | Meaning |
|---|---|---|
| `path` | required | A binary or a script. On Windows, `.exe` can be left out |
| `interpreter` | by extension | How to launch a script, such as `["python3"]`. Known: `.py`, `.js`, `.mjs`, `.sh`, `.ps1`, `.rb` |
| `sha256` | written by rudo | The [fingerprint](#fingerprints) |
| `timeout` | 30 | Seconds, up to 1800 |
| `memory_mb` | 512 | Maximum memory, from 16 to 65536 |
| `max_output` | 1048576 | Bytes of stdout and of stderr, up to 16 MiB |
| `ok_exit` | `[0]` | Exit codes that mean success |
| `env` | none | Names of environment variables to pass on, or `"system"` for those that system components usually need |

On Windows, `.bat` and `.cmd` are not accepted, and a program built with MinGW must be linked with `-static`.

### Fingerprints

The first time a program is used, rudo writes its `sha256` in `rudo.json`. If the file changes, it does not run until you accept it with `rudo trust <program>`; in a compiled program, that can be one more step of the build. The fingerprint covers the file in `path`, not what a script imports.

A script has the same fingerprint on every system. A binary has one for each: `{"linux": "…", "windows": "…"}`.

### Effects

Every program step says what happens if it is interrupted halfway:

| `effects` | Meaning | When resuming |
|---|---|---|
| `pure` | It only computes | It runs again |
| `idempotent` | Repeating it changes nothing | It runs again |
| `once` | It must not be repeated: a payment, an email | rudo stops and asks for `--resume-uncertain retry` or `skip` |

A `once` step that finished is not repeated when you correct a program. **Changing its flow does repeat it.**

## Contexts

A model step with `context = "rules"` gets every text file of that folder before its prompt, sorted by path. They count towards its [`ctx`](language.md#context-budget). At most 1 MiB per folder.

## Results

`rudo run` writes to `results/<flow>.jsonl`, or to `output.jsonl` if the flow was given as a file. `--out` changes it. There are two kinds of line:

| Line | Has | Main fields |
|---|---|---|
| A finished input | `id` | `status` (`accepted`, `rejected`), `response`, `reason`, `rejected_step`, `attempts`, `seconds` |
| A finished step | `doc` (its input) and `step` | `status`, `output`, `reason`, `attempts`, `seconds` |

If an input appears twice, the last line counts:

```python
import json
lines = [json.loads(line) for line in open("results/extract.jsonl", encoding="utf-8")]
last = {line["id"]: line for line in lines if "id" in line}
responses = {id: line["response"] for id, line in last.items() if line["status"] == "accepted"}
```

Results, traces and recordings contain your inputs: do not publish them if they are private.

### Resuming

Each step is stored as it finishes, so the same command continues after an interruption. What is already in the file, accepted or rejected, is not repeated.

An input runs again if it changes, or if its flow, models, programs, contexts or `--seed` do; with several steps, only from the first one that changed. rudo does not see a new version of a model under the same name: use another `--out` or delete the file.

### Why was it rejected?

```sh
rudo explain results/extract.jsonl invoice-01.txt

rudo run extract inputs/ --out again.jsonl --trace trace.jsonl      # stores every prompt and response
rudo explain again.jsonl invoice-01.txt --trace trace.jsonl         # and shows them
```

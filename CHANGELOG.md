# Changelog

Before 1.0, a change in the second number can break something; it is listed first.

## 0.9.0

The first public version.

- **Breaking:** `install.sh` and `install.ps1` only install the package they come in. To download the latest version: `curl -fsSL https://get.farlier.org/rudo | sh`.
- On Linux, a program can no longer leave another one running in a new session (`setsid`).
- A step whose fields are all `enum` or `bool` needs no `check`, and `doctor` no longer warns about it.
- The example of `rudo new` rejects an invoice that does not add up, instead of letting the model change the total.
- `rudo test` counts an expected rejection apart from the retries, and `doctor` proposes the inputs of the project.
- Shorter documentation, in four guides.

## Before

These versions were not published.

- **0.8** `rudo doctor` replaces `validate`. Readable output in the terminal, `csv` with semicolons or tabs, `--model-timeout`, and exit code 5 when the results cannot be written. A program accepted with `rudo trust` does its results again.
- **0.7** Inputs with fields, JSON data for programs, `rudo trust`, and the libraries for Python, JavaScript and C++.
- **0.6** Projects, `rudo new`, named models, flows that call other flows, lists of objects, comparing models and recordings. Everything in English.
- **0.3** `rudo doctor`, packages and installers for Windows and Linux, `temperature`, `--seed` and `--progress`.
- **0.2** Linux, scripts as programs, input formats, contexts and `--json`.

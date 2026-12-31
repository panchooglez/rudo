<p align="center"><img src="docs/rudo.svg" width="120" alt=""></p>

<h1 align="center">rudo</h1>

<p align="center"><b>Code and small models, in the same flow.</b><br>
The model reads what people write. Your code computes and decides. rudo checks every step.</p>

<p align="center">
<a href="LICENSE"><img src="https://img.shields.io/badge/license-MIT-informational" alt="MIT license"></a>
</p>

A small model that runs on a laptop is good at reading and bad at arithmetic, rules and staying on topic. rudo lets it do only the reading: you write a flow of small steps, each one with a type and a rule, and everything else is your own code.

```flow
flow shipping

step read
  model  = "small"
  prompt = """
{input}

From the note above, copy the weight in kilos, or 0 if it gives none.
Then say if it is urgent.
"""
  output = { kg: number, urgent: bool }
  check  = kg > 0

step price
  exec    = "rate"
  args    = [read.kg, read.urgent]
  effects = pure
  output  = { price: number }
  check   = price > 0
```

Three notes, a real run with a 4B model on a laptop:

```text
$ rudo run shipping inputs/

✓ [1/3] box.txt                  1.9 s  kg: 2.5 · urgent: false · price: 6.5
✗ [2/3] question.txt             1.3 s  rejected after 1 attempt
      step `read`: The check `kg > 0` failed with kg=0
✓ [3/3] tomorrow.txt             1.8 s  kg: 0.8 · urgent: true · price: 9.6
```

`tomorrow.txt` says _“Two parcels to Las Palmas, 800 g in total. They must arrive tomorrow!”_. `question.txt` only asks how long a parcel takes, so it is set aside instead of getting an invented price.

`small` is a model of [Ollama](https://ollama.com) and `rate`, a three-line Python script. Both are declared in `rudo.json`. The whole project is in [examples/shipping](examples/shipping).

## What it gives you

- **Nothing invalid gets through.** An answer that breaks its type or its `check` is retried or rejected, with the reason.
- **It always ends.** There are no loops, and the maximum number of calls is known before running.
- **You know how often it is wrong.** `rudo test` measures a flow against your own cases, and tells a real improvement from luck.
- **It continues where it stopped.** Each step is stored as it finishes.
- **It stays on your computer.** rudo only connects to Ollama, at `127.0.0.1`.
- **One executable, no dependencies.** C++23 and the standard library.

## Install

```sh
curl -fsSL https://get.farlier.org/rudo | sh        # Linux, x64 and ARM64
irm https://get.farlier.org/rudo.ps1 | iex          # Windows 10 and 11, in PowerShell
```

Or download a package from [Releases](https://github.com/panchooglez/rudo/releases) and run the `install` script inside. Neither needs administrator rights. To build it from source, see [CONTRIBUTING](CONTRIBUTING.md).

## Start

With [Ollama](https://ollama.com/download) running:

```sh
ollama pull qwen3:4b-instruct
rudo new shop                   # a project with an example that works
cd shop
rudo doctor                     # is everything ready?
rudo run extract inputs/        # process a folder
rudo test                       # how often is it right?
```

| Command                               |                                                            |
| ------------------------------------- | ---------------------------------------------------------- |
| `rudo new <folder>`                   | create a project                                           |
| `rudo doctor [<flow>...]`             | check flows, models and programs, without running anything |
| `rudo run <flow> <input>`             | process a file, a folder or stdin (`-`)                    |
| `rudo test [<flow>]`                  | measure the accuracy; with several `--model`, compare them |
| `rudo compare <measurements> <A> <B>` | is the difference real, or luck?                           |
| `rudo explain <results> <input>`      | what happened to an input, step by step                    |
| `rudo trust <program>...`             | accept a program of yours that has changed                 |

`rudo help` lists every option.

## Use it from your program

```python
import rudo   # clients/python/rudo.py: one file, no dependencies

answer = rudo.run("shipping", "A box of 2.5 kg to Seville", folder="shipping")
print(answer.response if answer.accepted else answer.reason)
```

Also for [JavaScript, C++ and any language that reads JSON](docs/embedding.md).

## Documentation

- [The flow language](docs/language.md)
- [Projects, `rudo.json` and results](docs/projects.md)
- [Testing and comparing models](docs/testing.md)
- [Using rudo from your program](docs/embedding.md)
- [Security](SECURITY.md): **a flow runs programs; read a project before you run it**
- [Contributing](CONTRIBUTING.md) and [architecture](CONTRIBUTING.md#architecture)

rudo is in beta: before 1.0, the language can still change. The [changelog](CHANGELOG.md) says how.

<sub>Named after the hero of _Gachiakuta_, whose gloves turn rubbish into tools. The drawing is original, and the project is not related to the work. [MIT](LICENSE) license.</sub>

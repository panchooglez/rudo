# Security

**A flow runs the programs of its `rudo.json`, and rudo does not ask.** Read both before you run a project that is not yours.

## What rudo protects

- A `.flow` only names programs. Their paths, interpreters and limits come from `rudo.json`.
- Arguments never go through a shell. They are values written in the flow, or an `enum`, a `number` or a `bool`: free text only arrives through stdin.
- A program that has changed does not run until you [accept it](docs/projects.md#fingerprints).
- Each program runs in a new folder, without environment variables and with limits of time, memory and output. When it ends, so does whatever it launched.
- rudo only connects to `127.0.0.1`.
- What a model answers is data. It is checked against its type, and never read as an instruction or a template.

## What it does not

- Programs can use the network and the disk.
- The first fingerprint trusts the file as it is. It does not cover the interpreter or what a script imports.
- A document can carry instructions for the model. Types and rules limit what they achieve, but a consistent lie gets through: [measure it](docs/testing.md).
- On macOS there is no memory limit, and a program can leave another one running in a new session.

## Reporting a vulnerability

Do not open a public issue. Use [Report a vulnerability](https://github.com/panchooglez/rudo/security/advisories/new), with the steps to reproduce it. Before 1.0, only the latest version gets fixes.

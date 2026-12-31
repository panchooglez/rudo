# Using rudo from your program

There are libraries for Python, JavaScript and C++. They launch the `rudo` executable, so a failure in a flow cannot bring your program down. To ship rudo with your program, put the executable next to it and give its path in `executable`.

- **The flow** is a name, if `folder` is that of a project, or the path of a `.flow` file.
- **The input** is one text, or one object if the flow declares [fields](language.md#inputs-with-fields). A flow that divides it into several is an error: use `rudo run` with a file.
- **The answer** is accepted, with its fields, or rejected, with a reason. Plan for both.
- **Stopping** ends the model call and the programs at once.
- **`args`** takes any other option of `rudo run`, such as `["--seed", "7"]`.

## Python

Copy [`rudo.py`](../clients/python/rudo.py) into your project. Python 3.9 or later.

```python
import rudo

try:
    answer = rudo.run("shipping", "A box of 2.5 kg to Seville", folder="shipping",
                      on_progress=lambda e: print(e["step"], e["status"]))
except rudo.NoModel:
    print("Start Ollama")
else:
    print(answer.response if answer.accepted else answer.reason)
```

To stop it, set the `threading.Event` given in `stop`: `run` raises `rudo.Stopped`. Any other failure is a `rudo.RudoError`.

## JavaScript

Copy [`rudo.mjs`](../clients/javascript/rudo.mjs) into your project. Node.js 18 or later.

```js
import { run } from "./rudo.mjs";

const answer = await run("shipping", "A box of 2.5 kg to Seville", {
  folder: "shipping",
  onProgress: (e) => console.log(e.step, e.status),
});
console.log(answer.accepted ? answer.response : answer.reason);
```

To stop it, use the `signal` of an `AbortController`. Failures are a `RudoError` with `code` `"NO_MODEL"`, `"STOPPED"` or `"FAILED"`.

## C++

```cmake
set(RUDO_CLI ON CACHE BOOL "" FORCE)   # also build the executable
add_subdirectory(rudo)
target_link_libraries(my_app PRIVATE rudo::core)
```

```cpp
#include "client/client.hpp"

const auto answer = rudo::client::run("shipping", "A box of 2.5 kg to Seville", {.folder = "shipping"});
if (answer.ok()) std::puts(rudo::dump(answer.response).c_str());
```

`run` waits. To keep a window alive, call it from a `std::jthread` and pass its token in `.stop`; `.on_progress` tells how it goes.

Only `client/client.hpp` and `core/json.hpp` are public. The other headers can change at any time.

## Any other language

Launch `rudo run <flow> - --json` and send the input through stdin. Each line of stdout is a JSON object; stderr is for people. Nothing is written to a file unless you give `--out`.

`SIGINT` finishes the current input and stops. Killing the process stops everything at once.

### Events

| `event` | When | Fields |
|---|---|---|
| `start` | `run`, `test`: a flow begins | `flow`; in `test`, `model` and `cases` |
| `step` | `run --progress`: a step starts or ends | `id`, `step`, `status` (`started`, `accepted`, `rejected`), `number`, `total`; with `over`, `item` and `items`; at the end, `seconds` |
| `input` | `run`: an input ends | `id`, `status` (`accepted`, `rejected`, `skipped`), `response`, `reason`, `rejected_step`, `steps`, `attempts`, `tokens_in`, `tokens_out`, `seconds` |
| `case` | `test`: a case ends | `id`, `result`, `reason`, `mismatches` (`field`, `expected`, `got`), `step` |
| `end` | `run`, `test`: a flow ends | `inputs`, `accepted`, `rejected`, `skipped`; in `test`, `measurement` |
| `engine` | `doctor`: Ollama was checked | `ready`, `message` |
| `check` | `doctor`: a file was checked | `file`, `ready`, `diagnostics` (`line`, `column`, `warning`, `message`), `missing_models` |
| `error` | It cannot go on | `message` |

Ignore the events and fields you do not know: new ones can appear. `total` counts the steps written in the flow, and a route can skip some. `skipped` is an input already done, with `previous` saying how it ended.

### Exit codes

| Code | Meaning |
|---|---|
| 0 | All good |
| 1 | Wrong usage, flow, configuration or input. In `doctor`, any problem but Ollama |
| 2 | Some inputs were rejected, or `--min-acc` was not reached |
| 3 | The model does not respond or is not downloaded |
| 4 | A program could not be launched, or a `once` step was left halfway |
| 5 | The results could not be written |
| 130 | Interrupted |

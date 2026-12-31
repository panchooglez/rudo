"""Run rudo flows from Python. Copy this file into your project: it only uses the standard library.

    import rudo

    answer = rudo.run("extract", {"text": text}, folder="shop")
    if answer.accepted:
        print(answer.response["total"])
    else:
        print(answer.reason)

It launches the `rudo` executable and reads its events (docs/embedding.md). Python 3.9 or later.
"""
from __future__ import annotations

import json
import subprocess
import threading
from dataclasses import dataclass, field
from typing import Any, Callable, Optional, Sequence, Union

__all__ = ["Answer", "NoModel", "RudoError", "Stopped", "run"]

_EXIT_NO_MODEL = 3


class RudoError(Exception):
    """rudo could not run the flow: it has errors, a program is missing, it divides the input…"""


class NoModel(RudoError):
    """Ollama does not respond, or lacks the model."""


class Stopped(RudoError):
    """`stop` was set while the flow was running."""


@dataclass
class Answer:
    accepted: bool
    response: dict = field(default_factory=dict)  # the fields of the flow, if it was accepted
    reason: str = ""                              # why it was rejected
    event: dict = field(default_factory=dict)     # everything rudo says about it: attempts, tokens, seconds…


def run(
    flow: str,
    input: Union[str, dict],
    *,
    folder: Optional[str] = None,
    on_progress: Optional[Callable[[dict], Any]] = None,
    stop: Optional[threading.Event] = None,
    args: Sequence[str] = (),
    executable: str = "rudo",
) -> Answer:
    """Runs a flow with one input and waits for its answer.

    flow         the name of a flow of the project in `folder`, or the path of a .flow file
    input        a text, or a dict if the flow declares `input = { … }`
    on_progress  gets a `step` event when each step starts and ends
    stop         set it from another thread to stop the flow, the model and the programs
    args         more options of `rudo run`, such as ["--seed", "7"]
    """
    text = input if isinstance(input, str) else json.dumps(input, ensure_ascii=False)
    command = [executable, "run", flow, "-", "--json", "--progress", *args]
    try:
        process = subprocess.Popen(command, cwd=folder, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    except OSError as error:
        raise RudoError(f"cannot launch `{executable}`: {error}") from error

    messages: list = []
    finished = threading.Event()
    helpers = [
        threading.Thread(target=_send, args=(process, text.encode("utf-8")), daemon=True),
        threading.Thread(target=lambda: messages.append(process.stderr.read()), daemon=True),
    ]
    if stop is not None:
        helpers.append(threading.Thread(target=_kill_on, args=(stop, finished, process), daemon=True))
    for helper in helpers:
        helper.start()

    answered, error = None, ""
    try:
        for line in process.stdout:
            event = json.loads(line)
            if event["event"] == "step" and on_progress:
                on_progress(event)
            elif event["event"] == "input":
                if answered is not None:
                    raise RudoError("the flow divided this input into several, and here there is one answer: run it on a file with `rudo run`")
                answered = event
            elif event["event"] == "error":
                error = event["message"]
        code = process.wait()
    finally:  # also if on_progress raises: nothing is left running
        finished.set()
        if process.poll() is None:
            process.kill()
            process.wait()
        for helper in helpers:
            helper.join()
        process.stdout.close()
        process.stderr.close()

    if answered is not None:
        return Answer(answered["status"] == "accepted", answered.get("response") or {}, answered.get("reason", ""), answered)
    if stop is not None and stop.is_set():
        raise Stopped("stopped")
    if code == 0:
        raise RudoError("the flow found no input in what it was given")
    message = error or b"".join(messages).decode("utf-8", "replace").strip()
    raise (NoModel if code == _EXIT_NO_MODEL else RudoError)(message)


def _send(process, data):
    try:
        process.stdin.write(data)
        process.stdin.close()
    except OSError:
        pass  # rudo ended without reading it: its exit code tells why


def _kill_on(stop, finished, process):
    while not finished.is_set():
        if stop.wait(0.05):
            process.kill()
            return

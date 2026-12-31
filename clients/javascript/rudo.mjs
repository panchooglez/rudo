// Run rudo flows from Node.js. Copy this file into your project: it has no dependencies.
//
//   import { run } from "./rudo.mjs";
//
//   const answer = await run("extract", { text }, { folder: "shop" });
//   if (answer.accepted) console.log(answer.response.total);
//   else console.log(answer.reason);
//
// It launches the `rudo` executable and reads its events (docs/embedding.md). Node.js 18 or later.
import { spawn } from "node:child_process";
import { createInterface } from "node:readline";

const EXIT_NO_MODEL = 3;

/** rudo could not run the flow. `code`: "NO_MODEL" (Ollama does not respond, or lacks the model), "STOPPED" or "FAILED". */
export class RudoError extends Error {
  constructor(message, code = "FAILED") {
    super(message);
    this.name = "RudoError";
    this.code = code;
  }
}

/**
 * Runs a flow with one input.
 * @param {string} flow the name of a flow of the project in `folder`, or the path of a .flow file
 * @param {string | object} input a text, or an object if the flow declares `input = { … }`
 * @param {object} [options]
 * @param {string} [options.folder] where to run: the folder of the project
 * @param {(event: object) => void} [options.onProgress] gets a `step` event when each step starts and ends
 * @param {AbortSignal} [options.signal] stops the flow, the model and the programs
 * @param {string[]} [options.args] more options of `rudo run`, such as ["--seed", "7"]
 * @param {string} [options.executable]
 * @returns {Promise<{accepted: boolean, response: object, reason: string, event: object}>}
 */
export async function run(flow, input, { folder, onProgress, signal, args = [], executable = "rudo" } = {}) {
  if (signal?.aborted) throw new RudoError("stopped", "STOPPED");
  const child = spawn(executable, ["run", flow, "-", "--json", "--progress", ...args], { cwd: folder, windowsHide: true });
  const ended = new Promise((resolve) => {
    child.once("error", (error) => resolve({ error }));
    child.once("close", (code) => resolve({ code }));
  });
  const kill = () => child.kill("SIGKILL");
  signal?.addEventListener("abort", kill, { once: true });

  let messages = "";
  child.stderr.setEncoding("utf8").on("data", (text) => (messages += text));
  child.stdin.on("error", () => {}); // rudo ended without reading it: its exit code tells why
  child.stdin.end(typeof input === "string" ? input : JSON.stringify(input));

  let answered;
  let failure = "";
  try {
    for await (const line of createInterface({ input: child.stdout, crlfDelay: Infinity })) {
      const event = JSON.parse(line);
      if (event.event === "step") onProgress?.(event);
      else if (event.event === "input") {
        if (answered) throw new RudoError("the flow divided this input into several, and here there is one answer: run it on a file with `rudo run`");
        answered = event;
      } else if (event.event === "error") failure = event.message;
    }
  } catch (error) {
    kill(); // there is a second answer, or onProgress threw: nothing is left running
    throw error;
  } finally {
    signal?.removeEventListener("abort", kill);
  }
  const { code, error } = await ended;
  if (error) throw new RudoError(`cannot launch \`${executable}\`: ${error.message}`);
  if (answered) return { accepted: answered.status === "accepted", response: answered.response ?? {}, reason: answered.reason ?? "", event: answered };
  if (signal?.aborted) throw new RudoError("stopped", "STOPPED");
  if (code === 0) throw new RudoError("the flow found no input in what it was given");
  throw new RudoError(failure || messages.trim(), code === EXIT_NO_MODEL ? "NO_MODEL" : "FAILED");
}

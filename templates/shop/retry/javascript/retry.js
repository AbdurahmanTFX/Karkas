// Makes a failed call again, with growing waits, until it works or no attempt is left.
const pause = (seconds) => new Promise((resume) => { setTimeout(resume, seconds * 1000); });

// What call() answers, a promise or not. first: seconds before the second attempt, then twice as long each time, up to `longest`.
// final(error): true when trying again would not help. When no attempt is left the last error goes on.
export async function retry(call, { attempts = 5, first = 0.1, longest = 10, final = () => false, sleep = pause, chance = Math.random } = {}) {
  let wait = first;
  for (let attempt = 1; ; attempt += 1) {
    try {
      return await call();
    } catch (error) {
      if (attempt >= attempts || final(error)) throw error;
    }
    // At least half of the wait, the rest by chance: callers that failed together do not come back together.
    await sleep(Math.min(wait, longest) * (0.5 + chance() / 2));
    wait *= 2;
  }
}

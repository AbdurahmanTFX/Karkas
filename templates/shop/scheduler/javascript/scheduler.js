// Calls things at their time and again every so often. The program calls run() and sleeps as long as it says.
// A call that is async is not waited for and has to deal with its own errors.
const steadySeconds = () => performance.now() / 1000;

export class Scheduler {
  constructor(clock = steadySeconds) {
    this.clock = clock;
    this.entries = new Map(); // id -> { time, period (0: once), call }
    this.last = 0;
  }

  // Its number, for cancel(); `time` is a time of the clock.
  at(time, call) {
    return this.add({ time, period: 0, call });
  }

  // For the first time after one period, which is more than 0 seconds.
  every(period, call) {
    return this.add({ time: this.clock() + period, period, call });
  }

  cancel(id) {
    return this.entries.delete(id);
  }

  // Calls what is due; the seconds until the next call, undefined when there is none. An error of a call goes on, those behind it are
  // called by the next run().
  run() {
    const now = this.clock();
    const due = [...this.entries].filter(([, entry]) => entry.time <= now).sort(([, a], [, b]) => a.time - b.time);
    for (const [id, entry] of due) {
      if (!this.entries.has(id)) continue; // a call before it cancelled it
      if (entry.period > 0) entry.time += entry.period * (Math.floor((now - entry.time) / entry.period) + 1); // the missed ones are left out
      else this.entries.delete(id);
      entry.call();
    }
    if (this.entries.size === 0) return undefined;
    return Math.max(0, Math.min(...[...this.entries.values()].map((entry) => entry.time)) - this.clock());
  }

  add(entry) {
    this.last += 1;
    this.entries.set(this.last, entry);
    return this.last;
  }
}

// Holds jobs for workers: the urgent first, a failed one again, a lost one to somebody else. In memory.
const steadySeconds = () => performance.now() / 1000;

export class JobQueue {
  // A job is given at most `attempts` times; a worker has `time` seconds to answer.
  constructor(attempts, time, clock = steadySeconds) {
    this.attempts = attempts;
    this.time = time;
    this.clock = clock;
    this.last = 0;
    this.waiting = []; // { id, urgency, attempt, job }, the next one first
    this.taken = new Map(); // id -> the same with `until`
    this.lost = [];
  }

  add(job, urgency = 0) {
    this.last += 1;
    this.wait({ id: this.last, urgency, attempt: 0, job });
    return this.last;
  }

  // { id, attempt, job }, undefined when nothing waits.
  take() {
    const now = this.clock();
    for (const entry of [...this.taken.values()]) {
      if (now >= entry.until) this.again(entry);
    }
    const entry = this.waiting.shift();
    if (!entry) return undefined;
    entry.attempt += 1;
    entry.until = now + this.time;
    this.taken.set(entry.id, entry);
    return { id: entry.id, attempt: entry.attempt, job: entry.job };
  }

  // False: it was given to somebody else meanwhile.
  done(taken) {
    return this.owns(taken) && this.taken.delete(taken.id);
  }

  // The job comes again, or is dead when its attempts are used up. False: it was given to somebody else meanwhile.
  failed(taken) {
    if (!this.owns(taken)) return false;
    this.again(this.taken.get(taken.id));
    return true;
  }

  // The jobs whose every attempt was used.
  dead() {
    return [...this.lost];
  }

  // Waiting and taken.
  size() {
    return this.waiting.length + this.taken.size;
  }

  // Behind those that are as urgent.
  wait(entry) {
    const at = this.waiting.findIndex((other) => other.urgency < entry.urgency);
    this.waiting.splice(at < 0 ? this.waiting.length : at, 0, entry);
  }

  again(entry) {
    this.taken.delete(entry.id);
    if (entry.attempt < this.attempts) this.wait(entry);
    else this.lost.push(entry.job);
  }

  owns(taken) {
    return this.taken.get(taken.id)?.attempt === taken.attempt;
  }
}

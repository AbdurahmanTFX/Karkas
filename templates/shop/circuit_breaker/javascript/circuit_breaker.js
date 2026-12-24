// Stops calling a service that fails and tries it again with one call after a pause.
const steadySeconds = () => performance.now() / 1000;

export class CircuitBreaker {
  // After `failures` in a row calls are refused for `pause` seconds.
  constructor(failures, pause, clock = steadySeconds) {
    this.limit = failures;
    this.pause = pause;
    this.clock = clock;
    this.failed = 0; // in a row
    this.nextTry = 0;
  }

  // False: do not call now.
  allow() {
    if (this.failed < this.limit) return true;
    const now = this.clock();
    if (now < this.nextTry) return false;
    this.nextTry = now + this.pause; // when the trial never answers another one follows after the same pause
    return true;
  }

  // Of a call that was allowed.
  success() {
    this.failed = 0;
  }

  failure() {
    this.failed += 1;
    if (this.failed >= this.limit) this.nextTry = this.clock() + this.pause;
  }
}

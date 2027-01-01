// Turns the uneven time of frames into even steps of a simulation: the same game on a fast and on a slow machine.
//
//   for (let n = steps.advance(secondsOfTheFrame); n > 0; n -= 1) world.step(dt);
//   draw(between(world.before, world.now, steps.blend()));
export class FixedStep {
  // Seconds of a step; steps after one frame at most.
  constructor(dt, most = 5) {
    if (!(dt > 0)) throw new RangeError(`a step takes more than 0 seconds, not ${dt}`);
    if (!(most >= 1)) throw new RangeError(`a frame has at least 1 step, not ${most}`);
    this.dt = dt;
    this.most = most;
    this.behind = 0; // seconds that are no step yet
  }

  // `elapsed`: seconds since the last frame. The steps to make now.
  advance(elapsed) {
    this.behind += elapsed > 0 ? elapsed : 0; // no number is no time
    const steps = Math.floor(this.behind / this.dt);
    if (steps > this.most) {
      this.behind = 0;
      return this.most;
    }
    this.behind = Math.max(0, this.behind - steps * this.dt);
    return steps;
  }

  // 0 to 1.
  blend() {
    return this.behind / this.dt;
  }
}

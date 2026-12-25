// A tick every two seconds and tea after three; the clock of the example jumps as far as run() says.
import { Scheduler } from '../scheduler.js';

let now = 0;
const plan = new Scheduler(() => now);
const say = (text) => console.log(`${now} s  ${text}`);
const tick = plan.every(2, () => say('tick'));
plan.at(3, () => say('tea is ready'));
plan.at(7, () => {
  say('no more ticks');
  plan.cancel(tick);
});
for (let wait = plan.run(); wait !== undefined; wait = plan.run()) now += wait;

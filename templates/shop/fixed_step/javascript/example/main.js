// A ball at 2 m/s. The frames are uneven, one is a halt of three seconds; the steps are always 0.1 s.
import { FixedStep } from '../fixed_step.js';

const DT = 0.1;
const steps = new FixedStep(DT, 5);
let before = 0;
let now = 0;
for (const frame of [0.03, 0.09, 0.25, 0.1, 3.0, 0.05]) {
  const due = steps.advance(frame);
  for (let n = 0; n < due; n += 1) [before, now] = [now, now + 2 * DT];
  const drawn = before + (now - before) * steps.blend();
  console.log(`frame ${String(frame).padEnd(4)} s  steps ${due}  ball at ${now.toFixed(1)} m, drawn at ${drawn.toFixed(2)} m`);
}

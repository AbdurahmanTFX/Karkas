// A player runs through a level of 1000 x 300, the picture is 320 x 180. Two seconds in each mode.
import { Camera2D } from '../camera_2d.js';

const DT = 1 / 60;
const camera = new Camera2D({ view: { width: 320, height: 180 }, lag: 60, speed: 100 });
camera.setBounds({ left: 0, top: 0, right: 1000, bottom: 300 });
let x = 0;
for (const mode of ['rigid', 'lag', 'smooth']) {
  camera.setMode(mode);
  for (let frame = 0; frame < 120; frame += 1) {
    x += 150 * DT;
    const place = camera.update({ x, y: 150 }, DT);
    if (frame % 40 === 39) console.log(`${mode.padEnd(6)}  player ${x.toFixed(0).padStart(4)}  camera ${place.x.toFixed(0).padStart(4)}, ${place.y.toFixed(0)}`);
  }
}

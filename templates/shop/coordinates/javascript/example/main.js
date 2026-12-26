// A ball of a world where y goes up, drawn in a window; a click in the window, found in a small map of the same level.
import { flipY, fromShare, toShare } from '../coordinates.js';

const WINDOW = { width: 800, height: 600 };
const MAP = { width: 160, height: 120 };
for (const height of [0, 150, 600]) {
  const { x, y } = flipY({ x: 400, y: height }, WINDOW.height);
  console.log(`the ball is ${height} above the ground: draw it at ${x}, ${y}`);
}
const click = { x: 600, y: 150 };
const at = fromShare(toShare(click, WINDOW), MAP);
console.log(`a click at ${click.x}, ${click.y} is at ${at.x.toFixed(0)}, ${at.y.toFixed(0)} of the map`);

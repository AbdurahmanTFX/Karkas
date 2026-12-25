// An accent colour out of a settings file: numbers for a shader, half as bright, written back.
import { fromBytes, fromText, toBytes, toText } from '../colors.js';

for (const written of ['#ff8800', '#4af', '#20406080']) {
  const { r, g, b, a } = fromBytes(fromText(written));
  const dark = toText(toBytes({ r: r / 2, g: g / 2, b: b / 2, a }));
  const shown = [r, g, b, a].map((part) => part.toFixed(3)).join(' ');
  console.log(`${written.padEnd(9)}  for the shader ${shown}  half as bright ${dark}`);
}

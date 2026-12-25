// Turns a colour from numbers of 0 to 1 into bytes and into the text #rrggbb, and back.
//
//   const { r, g, b, a } = fromBytes(fromText('#ff8800')); // 1, 0.533, 0, 1

/** `color`: { r, g, b, a }, each from 0 to 1, without `a` it is full. The same as whole numbers from 0 to 255. */
export function toBytes({ r, g, b, a = 1 }) {
  const step = (part) => Math.floor(255 * (part > 0 ? Math.min(part, 1) : 0) + 0.5);
  return { r: step(r), g: step(g), b: step(b), a: step(a) };
}

/** `bytes`: { r, g, b, a }, each from 0 to 255. */
export function fromBytes({ r, g, b, a = 255 }) {
  return { r: r / 255, g: g / 255, b: b / 255, a: a / 255 };
}

/** '#rrggbb', with an opacity below 255 '#rrggbbaa'. */
export function toText({ r, g, b, a = 255 }) {
  const two = (part) => {
    if (!Number.isInteger(part) || part < 0 || part > 255) throw new RangeError(`a part of a colour is a whole number from 0 to 255, not ${part}`);
    return part.toString(16).padStart(2, '0');
  };
  const opacity = two(a);
  return `#${two(r)}${two(g)}${two(b)}${a < 255 ? opacity : ''}`;
}

/** '#rrggbb', '#rrggbbaa', '#rgb' or '#rgba'. Bytes. */
export function fromText(text) {
  if (!/^#(?:[0-9a-f]{3,4}|[0-9a-f]{6}|[0-9a-f]{8})$/i.test(text)) throw new RangeError(`${JSON.stringify(text)} is no colour: #rrggbb`);
  let digits = text.slice(1);
  if (digits.length < 6) digits = [...digits].map((d) => d + d).join('');
  const part = (at) => Number.parseInt(digits.slice(at, at + 2), 16);
  return { r: part(0), g: part(2), b: part(4), a: digits.length > 6 ? part(6) : 255 };
}

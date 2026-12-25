// Turns a point of a picture: y up or down, units of the picture or parts of its size.
//
//   const { x, y } = flipY(body.position, 600); // from a world where y goes up to a window 600 high

const NO_SIZE = 'a picture without width or height has no parts';

/** `place`: { x, y } in a picture of this height. The same place with y going the other way. */
export function flipY(place, height) {
  return { x: place.x, y: height - place.y };
}

/** `size`: { width, height }. The place as parts of them, 0 to 1 inside of the picture. */
export function toShare(place, size) {
  const { width, height } = size;
  if (!(width > 0 && height > 0)) throw new RangeError(NO_SIZE);
  return { x: place.x / width, y: place.y / height };
}

/** The place at these parts of a picture of this size. */
export function fromShare(share, size) {
  const { width, height } = size;
  if (!(width > 0 && height > 0)) throw new RangeError(NO_SIZE);
  return { x: share.x * width, y: share.y * height };
}

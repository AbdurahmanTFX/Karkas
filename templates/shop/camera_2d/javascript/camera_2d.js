// Says where the camera of a 2D game looks while it follows the player: rigid, with a lag or smooth.
//
//   const camera = new Camera2D({ view: { width: 320, height: 180 }, mode: 'smooth' });
//   const { x, y } = camera.update(player, dt); // draw everything moved by (160 - x, 90 - y)
const MODES = ['rigid', 'lag', 'smooth'];

export class Camera2D {
  // `view`: the picture. `lag`: how far behind it may be, `speed`: how fast it catches up, a second (mode lag).
  // `halfLife`: seconds for half of the way (mode smooth). `change`: seconds from one mode to another.
  constructor({ view = { width: 0, height: 0 }, mode = 'rigid', lag = 80, speed = 200, halfLife = 0.15, change = 0.3 } = {}) {
    if (!(halfLife > 0)) throw new RangeError('halfLife must be more than 0');
    this.view = view;
    this.mode = known(mode);
    this.lag = lag;
    this.speed = speed;
    this.halfLife = halfLife;
    this.change = change;
    this.level = null;
    this.place = null; // where it looks, without the borders of the level; null: nothing was drawn yet
    this.own = null; // where the mode alone would look
    this.rest = { x: 0, y: 0 }; // from there to where it looked when the mode changed
    this.left = 0; // seconds of the change
    this.isNew = false;
  }

  // 'rigid', 'lag' or 'smooth'.
  setMode(mode) {
    if (known(mode) === this.mode) return;
    this.mode = mode;
    this.own = this.place;
    this.isNew = this.place !== null;
  }

  // { left, top, right, bottom } of the level, null: no borders. They count from the next update on.
  setBounds(level) {
    if (level && (level.right < level.left || level.bottom < level.top)) throw new RangeError('a level goes from left to right and from top to bottom');
    this.level = level;
  }

  // `player`: anything with x and y. `dt`: seconds since the last call. The point of the world in the middle of the picture.
  update(player, dt) {
    const time = Math.max(0, dt);
    if (!this.place) {
      this.place = { x: player.x, y: player.y };
      this.own = this.place;
      return this.inside(this.place);
    }
    this.own = this.follow(player, time);
    if (this.isNew) {
      this.rest = { x: this.place.x - this.own.x, y: this.place.y - this.own.y };
      this.left = this.change;
      this.isNew = false;
    }
    this.left = Math.max(0, this.left - time);
    const part = this.left > 0 ? this.left / this.change : 0;
    this.place = { x: this.own.x + this.rest.x * part, y: this.own.y + this.rest.y * part };
    return this.inside(this.place);
  }

  follow(player, dt) {
    if (this.mode === 'rigid') return player;
    const dx = player.x - this.own.x;
    const dy = player.y - this.own.y;
    let behind = 0; // the part of the way that is left
    if (this.mode === 'smooth') {
      behind = 0.5 ** (dt / this.halfLife);
    } else {
      const way = Math.hypot(dx, dy);
      const left = Math.min(this.lag, way - this.speed * dt);
      if (left > 0) behind = left / way;
    }
    return { x: player.x - dx * behind, y: player.y - dy * behind };
  }

  inside(place) {
    if (!this.level) return { x: place.x, y: place.y };
    const { left, top, right, bottom } = this.level;
    return { x: between(place.x, left, right, this.view.width), y: between(place.y, top, bottom, this.view.height) };
  }
}

function known(mode) {
  if (!MODES.includes(mode)) throw new RangeError(`no mode ${mode}: ${MODES.join(', ')}`);
  return mode;
}

function between(at, first, last, size) {
  if (last - first < size) return (first + last) / 2;
  return Math.min(Math.max(at, first + size / 2), last - size / 2);
}

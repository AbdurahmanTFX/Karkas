import test from 'node:test';
import assert from 'node:assert/strict';
import { Camera2D } from '../../camera_2d.js';

const far = (a, b) => Math.hypot(a.x - b.x, a.y - b.y);
const at = (a, x, y) => assert.ok(far(a, { x, y }) <= 1e-9, `${a.x}, ${a.y} is not ${x}, ${y}`);
const near = (a, b) => assert.ok(Math.abs(a - b) <= 1e-6, `${a} is not ${b}`);

test('camera_2d.G1 rigid keeps the player in the middle', () => {
  const c = new Camera2D();
  at(c.update({ x: 3, y: 4 }, 0.016), 3, 4);
  at(c.update({ x: 500, y: -20 }, 0.016), 500, -20);
  const player = { x: 500.5, y: 900 };
  const place = c.update(player, 0.016);
  at(place, 500.5, 900);
  player.x = 0; // the same object may move on
  assert.equal(place.x, 500.5);
  const other = new Camera2D({ mode: 'smooth' });
  other.setMode('rigid');
  at(other.update({ x: 7, y: 8 }, 0.016), 7, 8);
  assert.throws(() => c.setMode('wild'), RangeError);
  assert.throws(() => new Camera2D({ mode: 'wild' }), RangeError);
});

test('camera_2d.G1 the first picture is on the player in any mode', () => {
  for (const mode of ['rigid', 'lag', 'smooth']) {
    const player = { x: 300, y: 70 };
    const c = new Camera2D({ mode, speed: 100, halfLife: 0.1 });
    at(c.update(player, 0.1), 300, 70);
    player.x = 320; // the camera remembers the place, not the object, and goes on from there
    at(c.update(player, 0.1), mode === 'rigid' ? 320 : 310, 70);
  }
});

test('camera_2d.G2 lag is never further behind than the limit', () => {
  const c = new Camera2D({ mode: 'lag', lag: 50, speed: 100 });
  c.update({ x: 0, y: 0 }, 0.1);
  let most = 0;
  for (let i = 1; i < 60; i += 1) {
    const player = { x: 30 * i, y: 40 * i }; // 500 a second, five times as fast as the camera
    const behind = far(c.update(player, 0.1), player);
    most = Math.max(most, behind);
    assert.ok(behind <= 50 + 1e-9);
  }
  near(most, 50);
  at(c.update({ x: 1800, y: 2400 }, 0.1), 1770, 2360); // behind, on the way of the player
});

test('camera_2d.G2 lag catches up when the player stands', () => {
  const c = new Camera2D({ mode: 'lag', lag: 50, speed: 100 });
  const player = { x: 40, y: 0 };
  c.update({ x: 0, y: 0 }, 0.1);
  at(c.update(player, 0.1), 10, 0);
  at(c.update(player, 0.1), 20, 0);
  at(c.update(player, 0), 20, 0);
  at(c.update(player, -1), 20, 0); // a clock that goes back is no time
  at(c.update(player, 0.15), 35, 0);
  at(c.update(player, 0.1), 40, 0);
  at(c.update(player, 0.1), 40, 0);
});

test('camera_2d.G3 smooth comes nearer and never passes the player', () => {
  const c = new Camera2D({ mode: 'smooth', halfLife: 0.2 });
  c.update({ x: 0, y: 0 }, 0.1);
  let before = 0;
  for (let i = 0; i < 40; i += 1) {
    const now = c.update({ x: 100, y: 50 }, i % 2 === 1 ? 0.05 : 0.3);
    assert.ok(now.x > before && now.x < 100);
    near(now.y, now.x / 2);
    before = now.x;
  }
  assert.ok(before > 99.9);
  assert.ok(c.update({ x: 100, y: 50 }, 1e6).x <= 100);
  assert.throws(() => new Camera2D({ halfLife: 0 }), RangeError);
});

test('camera_2d.G3 smooth goes the same way at any frame rate', () => {
  const [slow, fast] = [1, 2].map(() => new Camera2D({ mode: 'smooth', halfLife: 0.2 }));
  slow.update({ x: 0, y: 0 }, 0.1);
  fast.update({ x: 0, y: 0 }, 0.1);
  at(slow.update({ x: 100, y: 0 }, 0.2), 50, 0); // half of the way in its half life
  let step;
  for (let i = 0; i < 20; i += 1) step = fast.update({ x: 100, y: 0 }, 0.01);
  at(step, 50, 0);
});

test('camera_2d.G4 a new mode moves the picture without a jump', () => {
  for (const [first, second] of [['smooth', 'rigid'], ['smooth', 'lag'], ['lag', 'rigid'], ['rigid', 'smooth']]) {
    const c = new Camera2D({ mode: first, lag: 60, speed: 10, halfLife: 10, change: 0.5 });
    c.update({ x: 0, y: 0 }, 0.01);
    let place = c.update({ x: 50, y: 0 }, 0.01);
    const behind = 50 - place.x;
    c.setMode(second);
    for (let i = 0; i < 60; i += 1) {
      const now = c.update({ x: 50, y: 0 }, 0.01);
      assert.ok(far(now, place) <= (behind * 0.01) / 0.5 + 10 * 0.01 + 1e-9, `${first} to ${second}`);
      assert.ok(now.x >= place.x - 1e-9);
      place = now;
    }
  }
});

test('camera_2d.G4 after the change the new mode is there', () => {
  const c = new Camera2D({ mode: 'smooth', halfLife: 10, change: 0.5 });
  c.update({ x: 0, y: 0 }, 0.1);
  const start = c.update({ x: 100, y: 60 }, 0.1).x;
  c.setMode('rigid');
  const half = c.update({ x: 100, y: 60 }, 0.25);
  near(half.x, 100 - (100 - start) / 2);
  near(half.y, half.x * 0.6);
  at(c.update({ x: 100, y: 60 }, 0.25), 100, 60);
  at(c.update({ x: 180, y: 5 }, 0.01), 180, 5);
  c.setMode('rigid'); // the mode it is in already changes nothing
  at(c.update({ x: 300, y: 5 }, 0.01), 300, 5);
  const atOnce = new Camera2D({ mode: 'smooth', halfLife: 10, change: 0 });
  atOnce.update({ x: 0, y: 0 }, 0.1);
  atOnce.setMode('rigid');
  at(atOnce.update({ x: 100, y: 0 }, 0.01), 100, 0);
});

test('camera_2d.G5 the picture never leaves the level', () => {
  const c = new Camera2D({ view: { width: 200, height: 100 } });
  c.setBounds({ left: 0, top: 0, right: 1000, bottom: 400 });
  at(c.update({ x: 10, y: 390 }, 0.01), 100, 350);
  at(c.update({ x: 990, y: 20 }, 0.01), 900, 50);
  at(c.update({ x: 500, y: 200 }, 0.01), 500, 200);
  c.setBounds(null);
  at(c.update({ x: 10, y: 390 }, 0.01), 10, 390);
  assert.throws(() => c.setBounds({ left: 10, top: 0, right: 0, bottom: 10 }), RangeError);
  assert.throws(() => c.setBounds({ left: 0, top: 10, right: 10, bottom: 0 }), RangeError);
});

test('camera_2d.G5 a small level is in the middle', () => {
  const c = new Camera2D({ view: { width: 200, height: 100 } });
  c.setBounds({ left: 0, top: 0, right: 120, bottom: 400 });
  at(c.update({ x: 10, y: 200 }, 0.01), 60, 200);
  c.setBounds({ left: 7, top: 9, right: 7, bottom: 9 }); // a level of one point
  at(c.update({ x: 500, y: 200 }, 0.01), 7, 9);
  c.setBounds({ left: 0, top: 20, right: 1000, bottom: 80 });
  at(c.update({ x: 500, y: 200 }, 0.01), 500, 50);
});

import test from 'node:test';
import assert from 'node:assert/strict';
import { Settings } from '../../settings.js';

const editor = () => new Settings({ font: 'Mono', size: 12, dark: true }, { size: (size) => size > 0 });
const all = (s) => ['font', 'size', 'dark'].map((name) => s.get(name));

test('settings.G1 a setting has the value that was set last', () => {
  const s = editor();
  assert.equal(s.set('size', 14), true);
  assert.equal(s.set('size', 16), true);
  assert.deepEqual(all(s), ['Mono', 16, true]);
});

test('settings.G2 a value that does not fit is refused', () => {
  const s = editor();
  s.set('size', 14);
  for (const wrong of ['big', null, 0, NaN, true, [14], undefined]) assert.equal(s.set('size', wrong), false);
  assert.equal(s.get('size'), 14);
});

test('settings.G3 a name nobody defined is refused', () => {
  const s = editor();
  assert.equal(s.set('colour', 'red'), false);
  assert.equal(s.set('constructor', 'x'), false);
  assert.equal(s.get('colour'), undefined);
  assert.equal(s.save(), '{}');
});

test('settings.G4 a setting that was reset has its default', () => {
  const s = editor();
  s.set('size', 14);
  s.set('dark', false);
  s.reset('size');
  s.reset('colour');
  assert.deepEqual(all(s), ['Mono', 12, false]);
});

test('settings.G5 what was saved is loaded', () => {
  const s = editor();
  s.set('font', 'Sans "Ё"\n');
  s.set('size', 9);
  const t = editor();
  t.set('dark', false); // a file that does not name it brings the default back
  assert.deepEqual(t.load(s.save()), []);
  assert.deepEqual(all(t), ['Sans "Ё"\n', 9, true]);
});

test('settings.G5 only what differs from the defaults is saved', () => {
  const s = editor();
  s.set('size', 14);
  s.set('font', 'Sans');
  s.set('dark', false);
  s.set('dark', true);
  assert.equal(s.save(), '{\n  "font": "Sans",\n  "size": 14\n}');
});

test('settings.G6 a file with a wrong entry brings the others and says so', () => {
  const s = editor();
  assert.deepEqual(s.load('{"dark": false, "size": "big", "colour": "red", "font": "Sans"}'),
    ['size has a value that does not fit', 'colour is no setting']);
  assert.deepEqual(all(s), ['Sans', 12, false]);
});

test('settings.G6 a damaged file leaves the defaults and is told', () => {
  const s = editor();
  s.set('size', 14);
  for (const text of ['{"size": 9', '', '[1]', '7', 'null']) {
    assert.equal(s.load(text).length, 1);
    assert.equal(s.get('size'), 12);
  }
});

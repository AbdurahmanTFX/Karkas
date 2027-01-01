import test from 'node:test';
import assert from 'node:assert/strict';
import { mkdirSync, mkdtempSync, readdirSync, rmSync, writeFileSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { load, save } from '../../save_file.js';

const whole = (text) => text.endsWith('.');

function bench(t) {
  const dir = mkdtempSync(join(tmpdir(), 'save_file-'));
  t.after(() => rmSync(dir, { recursive: true }));
  return { dir, path: join(dir, 'notes.txt'), files: () => readdirSync(dir).sort() };
}

test('save_file.G1 what was saved is read again', (t) => {
  const { path } = bench(t);
  for (const text of ['\ufeffa\r\n\0Я\x1a b\n', '']) {
    save(path, text);
    assert.equal(load(path), text);
  }
});

test('save_file.G2 a save that fails leaves the file as it was', (t) => {
  const { dir, path } = bench(t);
  save(path, 'old');
  mkdirSync(`${path}.tmp`); // the text cannot be written aside
  assert.throws(() => save(path, 'new'), /EISDIR/);
  assert.equal(load(path), 'old');
  assert.throws(() => save(join(dir, 'no folder', 'x'), 'new'));
});

test('save_file.G2 nothing is left beside the file', (t) => {
  const { dir, path, files } = bench(t);
  save(path, 'one');
  assert.deepEqual(files(), ['notes.txt']);
  save(path, 'two');
  assert.deepEqual(files(), ['notes.txt', 'notes.txt.bak']);
  mkdirSync(join(dir, 'folder', 'full'), { recursive: true });
  assert.throws(() => save(join(dir, 'folder'), 'x')); // it cannot be put in place
  assert.deepEqual(files(), ['folder', 'notes.txt', 'notes.txt.bak']);
});

test('save_file.G3 a damaged file is read from its copy', (t) => {
  const { path } = bench(t);
  save(path, 'One.');
  save(path, 'Two.');
  assert.equal(load(path, whole), 'Two.');
  writeFileSync(path, 'Tw');
  assert.deepEqual([load(path, whole), load(path)], ['One.', 'Tw']);
  writeFileSync(path, Buffer.from([0xff, 0xfe]));
  assert.equal(load(path), 'One.');
  rmSync(path);
  assert.equal(load(path), 'One.');
});

test('save_file.G3 an error of good is a no', (t) => {
  const { path } = bench(t);
  save(path, '{"level": {"number": 1}}');
  save(path, '{}');
  assert.equal(load(path, (text) => JSON.parse(text).level.number === 1), '{"level": {"number": 1}}');
});

test('save_file.G3 a file nobody saved is no text', (t) => {
  const { path } = bench(t);
  assert.equal(load(path), undefined);
  save(path, 'bad');
  assert.equal(load(path, whole), undefined);
});

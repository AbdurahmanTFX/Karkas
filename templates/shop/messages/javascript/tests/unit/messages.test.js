import test from 'node:test';
import assert from 'node:assert/strict';
import { Messages } from '../../messages.js';

const texts = {
  en: { saved: 'Saved {name} in {folder}', bye: 'Goodbye', files: { one: '{count} file', other: '{count} files' } },
  ru: {
    saved: '{name} сохранён в {folder}',
    files: { one: '{count} файл', few: '{count} файла', many: '{count} файлов', other: '{count} файла' },
  },
};

function files(language, counts, word) {
  for (const count of counts) assert.equal(new Messages(language, texts).say('files', { count }), `${count} ${word}`);
}

test('messages.G1 a text comes with its values', () => {
  assert.equal(new Messages('en', texts).say('saved', { name: 'a.txt', folder: 'docs' }), 'Saved a.txt in docs');
  assert.equal(new Messages('ru', texts).say('saved', { name: 'a.txt', folder: 'docs' }), 'a.txt сохранён в docs');
});

test('messages.G1 a value is not read as a text', () => {
  assert.equal(new Messages('en', texts).say('saved', { name: '{folder}', folder: '$1{name}' }), 'Saved {folder} in $1{name}');
});

test('messages.G1 a place without a value stays', () => {
  assert.equal(new Messages('en', texts).say('saved', { name: 'a' }), 'Saved a in {folder}');
  assert.equal(new Messages('en', { en: { open: 'a { b' } }).say('open', { b: 'c' }), 'a { b');
});

test('messages.G2 a text the language lacks comes in the fallback one', () => {
  assert.equal(new Messages('ru', texts).say('bye'), 'Goodbye');
  assert.equal(new Messages('de', texts).say('bye'), 'Goodbye');
  assert.equal(new Messages('de', texts, 'ru').say('saved'), '{name} сохранён в {folder}');
});

test('messages.G2 texts and values may come from a class', () => {
  const austrian = Object.create(texts.en, { saved: { value: '{name}: gesichert' } });
  class File { get name() { return 'a.txt'; } }
  const m = new Messages('de-AT', { 'de-AT': austrian });
  assert.deepEqual([m.say('saved', new File()), m.say('bye')], ['a.txt: gesichert', 'Goodbye']);
  assert.equal(new Messages('en', { en: { odd: '{constructor} {toString}' } }).say('odd', new File()), '{constructor} {toString}');
});

test('messages.G2 a text nobody has comes as its key', () => {
  assert.equal(new Messages('ru', texts).say('missing'), 'missing');
  assert.equal(new Messages('ru', texts).say('files'), 'files'); // which form is meant?
  for (const key of ['constructor', 'toString', '__proto__']) assert.equal(new Messages('ru', texts).say(key), key);
  assert.equal(new Messages('constructor', texts).say('name'), 'name');
});

test('messages.G3 the plural forms of English', () => {
  files('en', [1], 'file');
  files('en', [0, 2, 11, 21, 101, 1.5], 'files');
});

test('messages.G3 the plural forms of Russian', () => {
  files('ru', [1, 21, 101], 'файл');
  files('ru', [2, 4, 22, 104, -3, 1.5], 'файла');
  files('ru', [0, 5, 11, 12, 14, 20, 111, 112, 114], 'файлов');
});

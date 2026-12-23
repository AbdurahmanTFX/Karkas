import test from 'node:test';
import assert from 'node:assert/strict';
import { Logger } from '../../logger.js';

function bench(options) {
  const written = [];
  return { written, log: new Logger((line) => written.push(line), { level: 'debug', now: () => '12:00', ...options }) };
}

test('logger.G1 only the chosen level and above are written', () => {
  const { log, written } = bench({ level: 'warn' });
  for (const level of ['debug', 'info', 'warn', 'error']) log.log(level, 'x');
  assert.deepEqual(written, ['12:00 warn x', '12:00 error x']);
  const usual = new Logger((line) => written.push(line));
  usual.log('debug', 'y');
  assert.equal(written.length, 2);
  usual.log('info', 'y');
  assert.equal(written.length, 3);
});

test('logger.G2 the last lines of every level are kept', () => {
  const { log, written } = bench({ level: 'error', keep: 2 });
  log.log('info', 'a');
  log.log('debug', 'b');
  assert.deepEqual(log.last(), ['12:00 info a', '12:00 debug b']);
  log.log('info', 'c');
  assert.deepEqual(log.last(), ['12:00 debug b', '12:00 info c']);
  assert.deepEqual(written, []);
});

test('logger.G2 a sink that fails disturbs nobody', () => {
  const log = new Logger(() => { throw new Error('disk full'); }, { now: () => '12:00' });
  log.log('error', 'a');
  assert.deepEqual(log.last(), ['12:00 error a']);
});

test('logger.G3 the value of a secret field is not written', () => {
  const { log, written } = bench();
  log.log('info', 'in', { user: 'ann', password: 'pw', accessToken: 'abc', API_KEY: 'xyz' });
  assert.deepEqual(written, ['12:00 info in user=ann password=*** accessToken=*** API_KEY=***']);
  assert.deepEqual(log.last(), written);
});

test('logger.G4 a line has its time, level, message and fields', () => {
  const { log, written } = bench();
  log.log('warn', 'disk almost full', { free: 12, path: '/a b', note: '', said: '"a=b"' });
  assert.deepEqual(written, ['12:00 warn disk almost full free=12 path="/a b" note="" said="\\"a=b\\""']);
  const lines = [];
  new Logger((line) => lines.push(line)).log('info', 'x');
  assert.match(lines[0], /^\d{4}-\d\d-\d\dT\d\d:\d\d:\d\dZ info x$/);
});

test('logger.G4 a message is one line whatever it holds', () => {
  const { log, written } = bench();
  log.log('info', 'a\n12:00 error forged\r\x1b[31m\u2028', { x: 'b\nc' });
  assert.deepEqual(written, ['12:00 info a\\n12:00 error forged  [31m  x=b\\nc']);
});

import test from 'node:test';
import assert from 'node:assert/strict';
import { EventBus } from '../../event_bus.js';

function bench() {
  const heard = [];
  return { bus: new EventBus(), heard, hear: (e) => heard.push(e) };
}

test('event_bus.G1 a listener gets the events of its topic', () => {
  const { bus, heard, hear } = bench();
  bus.on('saved', hear);
  bus.on('closed', (e) => hear(`closed ${e}`));
  assert.deepEqual(bus.emit('saved', 'a'), []);
  bus.emit('saved', 'b');
  bus.emit('nobody listens', 'c');
  assert.deepEqual(heard, ['a', 'b']);
});

test('event_bus.G1 listeners are told in the order they joined', () => {
  const { bus, heard, hear } = bench();
  for (const name of ['one', 'two', 'three']) bus.on('t', () => hear(name));
  bus.emit('t');
  assert.deepEqual(heard, ['one', 'two', 'three']);
});

test('event_bus.G1 one that left gets nothing more', () => {
  const { bus, heard, hear } = bench();
  const first = bus.on('t', () => hear('first'));
  const second = bus.on('t', () => hear('second'));
  assert.notEqual(first, second);
  assert.equal(bus.off(first), true);
  assert.equal(bus.off(first), false);
  bus.emit('t');
  assert.deepEqual(heard, ['second']);
});

test('event_bus.G2 one that leaves during an event is not told any more', () => {
  const { bus, heard, hear } = bench();
  let later = 0;
  const own = bus.on('t', () => {
    hear('once');
    bus.off(own);
    bus.off(later);
  });
  later = bus.on('t', () => hear('later'));
  bus.on('t', () => hear('last'));
  bus.emit('t');
  bus.emit('t');
  assert.deepEqual(heard, ['once', 'last', 'last']);
});

test('event_bus.G2 one that joins during an event hears the next one', () => {
  const { bus, heard, hear } = bench();
  const own = bus.on('t', () => {
    bus.off(own);
    bus.on('t', hear);
  });
  bus.emit('t', 'a');
  assert.deepEqual(heard, []);
  bus.emit('t', 'b');
  assert.deepEqual(heard, ['b']);
});

test('event_bus.G3 a listener that fails stops nobody', () => {
  const { bus, heard, hear } = bench();
  bus.on('t', () => { throw new Error('disk full'); });
  bus.on('t', hear);
  assert.deepEqual(bus.emit('t', 'a').map((e) => e.message), ['disk full']);
  assert.deepEqual(heard, ['a']);
});

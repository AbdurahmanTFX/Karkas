import test from 'node:test';
import assert from 'node:assert/strict';
import { StateMachine } from '../../state_machine.js';

const table = { new: { pay: 'paid', cancel: 'cancelled' }, paid: { send: 'sent', cancel: 'refunded', note: 'paid' } };

function bench() {
  const told = [];
  const order = new StateMachine('new', table, (...change) => told.push([...change, order.state()].join(' ')));
  return { order, told };
}

test('state_machine.G1 an event leads to the state of the table', () => {
  const order = new StateMachine('new', table);
  assert.equal(order.state(), 'new');
  assert.equal(order.fire('pay'), true);
  assert.equal(order.state(), 'paid');
  assert.equal(order.fire('cancel'), true); // the same event elsewhere leads elsewhere
  assert.equal(order.state(), 'refunded');
  assert.equal(order.fire('pay'), false); // a state the table does not name
});

test('state_machine.G2 an event that does not fit changes nothing', () => {
  const { order, told } = bench();
  assert.deepEqual([order.fire('send'), order.fire('fly'), order.fire('constructor')], [false, false, false]);
  assert.equal(order.state(), 'new');
  assert.deepEqual(told, []);
});

test('state_machine.G2 what fits can be asked before', () => {
  const { order } = bench();
  assert.deepEqual([order.can('pay'), order.can('send'), order.state()], [true, false, 'new']);
  order.fire('pay');
  assert.deepEqual([order.can('pay'), order.can('send')], [false, true]);
});

test('state_machine.G3 a change is told once and after it happened', () => {
  const { order, told } = bench();
  order.fire('pay');
  order.fire('note');
  assert.deepEqual(told, ['new pay paid paid', 'paid note paid paid']);
});

test('state_machine.G3 the listener may fire the next event', () => {
  const order = new StateMachine('new', table, (from, event, to) => { if (to === 'paid') order.fire('send'); });
  assert.equal(order.fire('pay'), true);
  assert.equal(order.state(), 'sent');
});

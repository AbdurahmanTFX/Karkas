import test from 'node:test';
import assert from 'node:assert/strict';
import { Router } from '../../router.js';

function notes() {
  const r = new Router();
  r.add('GET', '/notes/{id}', 'read');
  r.add('GET', '/notes/new', 'form');
  r.add('GET', '/notes', 'list');
  r.add('POST', '/notes', 'create');
  r.add('GET', '/{user}/notes/{id}', 'theirs');
  return r;
}
const NOTHING = { route: undefined, params: {}, allowed: [] };

test('router.G1 a path finds its route', () => {
  const r = notes();
  assert.equal(r.find('GET', '/notes').route, 'list');
  assert.equal(r.find('POST', '/notes').route, 'create');
  assert.deepEqual(r.find('GET', '/notes/7'), { route: 'read', params: { id: '7' }, allowed: ['GET'] });
  assert.deepEqual(r.find('GET', '/ann/notes/7').params, { user: 'ann', id: '7' });
});

test('router.G1 a fixed part goes before a parameter', () => {
  const r = notes();
  assert.deepEqual(r.find('GET', '/notes/new'), { route: 'form', params: {}, allowed: ['GET'] });
  r.add('GET', '/a/{x}/{y}', 'early');
  r.add('GET', '/{x}/b/c', 'late');
  r.add('GET', '/a/{x}/c', 'best');
  assert.equal(r.find('GET', '/a/b/c').route, 'best');
  assert.equal(r.find('GET', '/a/b/d').route, 'early');
});

test('router.G1 a path nobody added finds nothing', () => {
  const r = notes();
  for (const path of ['/', '', '/note', '/notes/7/8/9', '/notes/', 'notes', '/Notes', '/notes/{id}/']) {
    assert.deepEqual(r.find('GET', path), NOTHING);
  }
});

test('router.G2 parameters come decoded', () => {
  const r = notes();
  assert.deepEqual(r.find('GET', '/notes/a%20b').params, { id: 'a b' });
  assert.deepEqual(r.find('GET', '/notes/%D0%AF%d0%b9').params, { id: 'Яй' });
  assert.equal(r.find('GET', '/n%6Ftes/new').route, 'form');
});

test('router.G2 an encoded slash stays inside its part', () => {
  assert.deepEqual(notes().find('GET', '/notes/a%2Fb').params, { id: 'a/b' });
});

test('router.G2 a broken encoding stays as it is', () => {
  const r = notes();
  for (const text of ['100%', '%z1', '%1z', 'a%2']) assert.deepEqual(r.find('GET', `/notes/${text}`).params, { id: text });
});

test('router.G3 a path with other methods says which ones', () => {
  const r = notes();
  assert.deepEqual(r.find('DELETE', '/notes'), { route: undefined, params: {}, allowed: ['GET', 'POST'] });
  r.add('DELETE', '/notes/new', 'drop');
  assert.deepEqual(r.find('PUT', '/notes/new').allowed, ['GET', 'DELETE']);
});

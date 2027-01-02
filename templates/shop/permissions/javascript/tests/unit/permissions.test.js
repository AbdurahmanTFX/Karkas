import test from 'node:test';
import assert from 'node:assert/strict';
import { Permissions } from '../../permissions.js';

test('permissions.G1 a role may do what was granted to it', () => {
  const p = new Permissions();
  p.grant('editor', 'notes.edit');
  assert.equal(p.can('editor', 'notes.edit'), true);
  assert.equal(p.can('editor', 'notes.delete'), false);
  assert.equal(p.can('reader', 'notes.edit'), false);
});

test('permissions.G1 a role may do what the roles it includes may do', () => {
  const p = new Permissions();
  p.grant('reader', 'notes.read');
  p.grant('editor', 'notes.edit');
  p.grant('editor', 'notes.move');
  assert.equal(p.include('editor', 'reader'), true);
  assert.equal(p.include('ann', 'editor'), true);
  assert.equal(p.can('ann', 'notes.read'), true);
  assert.equal(p.can('ann', 'notes.edit'), true);
  assert.equal(p.can('reader', 'notes.edit'), false);
  assert.equal(p.can('ann', 'users.edit'), false);
});

test('permissions.G1 a star stands for everything under a name', () => {
  const p = new Permissions();
  p.grant('editor', 'notes.*');
  p.grant('admin', '*');
  assert.equal(p.can('editor', 'notes.edit'), true);
  assert.equal(p.can('editor', 'notes.tags.add'), true);
  assert.equal(p.can('editor', 'users.edit'), false);
  assert.equal(p.can('admin', 'users.edit'), true);
});

test('permissions.G1 what was taken back is not allowed any more', () => {
  const p = new Permissions();
  p.grant('editor', 'notes.edit');
  assert.equal(p.revoke('editor', 'notes.edit'), true);
  assert.equal(p.revoke('editor', 'notes.edit'), false);
  assert.equal(p.revoke('nobody', 'notes.edit'), false);
  assert.equal(p.can('editor', 'notes.edit'), false);
});

test('permissions.G1 a role that was taken out counts no more', () => {
  const p = new Permissions();
  p.grant('reader', 'notes.read');
  p.grant('editor', 'notes.edit');
  p.include('editor', 'reader');
  p.include('ann', 'editor');
  assert.equal(p.exclude('ann', 'reader'), false); // ann has it only through editor
  assert.equal(p.can('ann', 'notes.read'), true);
  assert.equal(p.exclude('ann', 'editor'), true);
  assert.equal(p.exclude('ann', 'editor'), false);
  assert.equal(p.exclude('nobody', 'editor'), false);
  assert.equal(p.can('ann', 'notes.edit'), false);
  assert.equal(p.can('ann', 'notes.read'), false);
  assert.equal(p.can('editor', 'notes.read'), true);
  assert.equal(p.include('editor', 'ann'), true); // no circle any more
});

test('permissions.G2 what nobody named is refused', () => {
  const p = new Permissions();
  assert.equal(p.can('editor', 'notes.edit'), false);
  p.grant('editor', 'notes.edit');
  assert.equal(p.can('', 'notes.edit'), false);
  assert.equal(p.can('editor', ''), false);
});

test('permissions.G2 a name that only begins alike is refused', () => {
  const p = new Permissions();
  p.grant('editor', 'notes.*');
  assert.equal(p.can('editor', 'notesbook.edit'), false);
  assert.equal(p.can('editor', 'notes'), false);
  assert.equal(p.can('editors', 'notes.edit'), false);
});

test('permissions.G3 two roles do not include each other', () => {
  const p = new Permissions();
  assert.equal(p.include('a', 'b'), true);
  assert.equal(p.include('b', 'c'), true);
  assert.equal(p.include('b', 'a'), false);
  assert.equal(p.include('c', 'a'), false);
  assert.equal(p.include('a', 'a'), false);
  p.grant('a', 'x');
  assert.equal(p.can('c', 'x'), false);
  assert.equal(p.include('a', 'c'), true); // two ways to one role are no circle
});

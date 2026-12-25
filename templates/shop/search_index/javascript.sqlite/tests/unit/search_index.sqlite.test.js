import test from 'node:test';
import assert from 'node:assert/strict';
import { mkdtempSync, rmSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { SearchIndex } from '../../search_index.js';

test('search_index sqlite the index is there after a restart', () => {
  const folder = mkdtempSync(join(tmpdir(), 'index-'));
  const path = join(folder, 'index.db');
  const first = new SearchIndex(path);
  first.add('tea.txt', 'Green tea');
  first.add(7, 'Tea, tea and tea');
  first.add('old', 'Tea');
  first.close();
  const second = new SearchIndex(path);
  assert.deepEqual(second.find('te'), [7, 'tea.txt', 'old']);
  assert.equal(second.remove('old'), true);
  second.add('tea.txt', 'Coffee');
  assert.deepEqual([second.find('tea'), second.find('coffee')], [[7], ['tea.txt']]);
  second.close();
  rmSync(folder, { recursive: true });
});

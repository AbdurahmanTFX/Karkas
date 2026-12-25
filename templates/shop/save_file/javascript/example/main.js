// Two saves; then the file is damaged, and the copy of the save before comes.
import { mkdtempSync, rmSync, writeFileSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { load, save } from '../save_file.js';

const whole = (text) => text.endsWith('end\n');
const folder = mkdtempSync(join(tmpdir(), 'save-'));
const game = join(folder, 'game.txt');
console.log('before the first save:', load(game));
save(game, 'level 1\nend\n');
save(game, 'level 2\nend\n');
console.log('saved:', load(game, whole).split('\n')[0]);
writeFileSync(game, 'level 3\n'); // another program stopped in the middle
console.log('damaged, so the copy:', load(game, whole).split('\n')[0]);
rmSync(folder, { recursive: true });

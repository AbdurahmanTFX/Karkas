// A sign-in is written without its password; after an error the last lines are at hand.
import { Logger } from '../logger.js';

const log = new Logger((line) => console.log(line), { level: 'info', now: () => '2026-01-31T09:30:00Z' });
log.log('debug', 'asking the database'); // below the level: only kept
log.log('info', 'signed in', { user: 'ann', password: 'hunter2' });
log.log('info', 'a visitor writes\n2026-01-31T09:30:01Z info all is well');
log.log('error', 'cannot save', { file: 'notes 1.txt' });
console.log('for the report:');
for (const line of log.last()) console.log(`  ${line}`);

// Three listeners, one of them fails, one leaves.
import { EventBus } from '../event_bus.js';

const bus = new EventBus();
bus.on('saved', (name) => console.log('  title bar:', name));
bus.on('saved', (name) => { throw new Error(`no room for a copy of ${name}`); });
const last = bus.on('saved', (name) => console.log('  list of files:', name));
console.log('saved notes.txt');
for (const error of bus.emit('saved', 'notes.txt')) console.log('  failed:', error.message);
bus.off(last);
console.log('saved plan.txt');
bus.emit('saved', 'plan.txt');
console.log("nobody listens to 'closed':", bus.emit('closed', 'plan.txt'));

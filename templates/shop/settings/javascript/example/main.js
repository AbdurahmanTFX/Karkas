// A size that must be more than 0; then a file somebody changed by hand.
import { Settings } from '../settings.js';

const settings = new Settings({ size: 12, theme: 'light', sound: true }, { size: (size) => size > 0 });
console.log('size 14:', settings.set('size', 14), ' size -3:', settings.set('size', -3), ' colour:', settings.set('colour', 'red'));
settings.set('theme', 'dark');
settings.reset('theme');
console.log('saved:', settings.save().split(/\s+/).join(' '));
for (const problem of settings.load('{"size": "big", "theme": "dark", "volume": 3}')) console.log('in the file:', problem);
console.log('now:', Object.fromEntries(['size', 'theme', 'sound'].map((name) => [name, settings.get(name)])));

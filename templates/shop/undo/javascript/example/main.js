// Three words are typed, two undone, one brought back, another one typed.
import { History } from '../undo.js';

const text = new History('');
for (const word of ['one', 'two', 'three']) text.push(`${text.state()} ${word}`.trim());
console.log('typed: ', text.state());
console.log('undo:  ', text.undo());
console.log('undo:  ', text.undo());
console.log('redo:  ', text.redo());
text.push(`${text.state()} more`);
console.log('typed: ', text.state());
console.log('redo:  ', text.redo(), '(what was undone is gone)');

// A phone and a computer of Ann: the phone falls asleep, then she signs out everywhere.
import { Sessions } from '../sessions.js';

let now = 0;
const sessions = new Sessions(30 * 60, 12 * 3600, () => now);
const phone = sessions.open('ann');
const desk = sessions.open('ann');
console.log('a token has', phone.length, 'signs, no two are the same:', phone !== desk);
for (now of [20 * 60, 40 * 60]) sessions.find(desk);
console.log('after 40 minutes the computer:', sessions.find(desk), ' the phone:', sessions.find(phone));
console.log('somebody guesses:', sessions.find('0'.repeat(64)));
sessions.open('ann');
console.log('signed out everywhere:', sessions.closeAll('ann'), 'sessions, the computer:', sessions.find(desk));

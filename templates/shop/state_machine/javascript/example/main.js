// An order from new to delivered; what does not fit is refused.
import { StateMachine } from '../state_machine.js';

const table = { new: { pay: 'paid', cancel: 'cancelled' }, paid: { send: 'sent' }, sent: { arrive: 'delivered' } };
const order = new StateMachine('new', table, (from, event, to) => console.log(`  ${from} -> ${to}`));
for (const event of ['send', 'pay', 'cancel', 'send', 'arrive']) {
  console.log(`${event}:`, order.can(event) ? 'moves' : 'refused');
  order.fire(event);
}
console.log('the order is', order.state());

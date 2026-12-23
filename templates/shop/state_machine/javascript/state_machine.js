// Moves from state to state by a table of what is allowed.
//
//   const order = new StateMachine('new', { new: { pay: 'paid', cancel: 'cancelled' }, paid: { send: 'sent' } });
export class StateMachine {
  // `table`: state -> event -> state. `listener(from, event, to)` hears of every change.
  constructor(start, table, listener = () => {}) {
    this.now = start;
    this.table = table;
    this.listener = listener;
  }

  state() {
    return this.now;
  }

  can(event) {
    return Object.hasOwn(this.table, this.now) && Object.hasOwn(this.table[this.now], event);
  }

  // False: it does not fit, nothing changed.
  fire(event) {
    if (!this.can(event)) return false;
    const from = this.now;
    this.now = this.table[from][event];
    this.listener(from, event, this.now);
    return true;
  }
}

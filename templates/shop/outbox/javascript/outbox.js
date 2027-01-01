// Keeps messages until their receiver has taken them, in their order, over a restart too.
//
// A message may arrive twice: when the program stops after the receiver took it and before that was stored. It has the same number then. The
// numbers begin at 1 again after a restart with nothing left: for a receiver that remembers them for longer put a mark of your own into the message.
export class Outbox {
  // `store(messages)` writes the list of { id, message } that waits before it returns (localStorage, writeFileSync) and throws when it
  // cannot; `stored` is what the last run left.
  constructor(store, stored = []) {
    this.store = store;
    this.messages = [...stored];
    this.last = Math.max(0, ...this.messages.map((m) => m.id));
  }

  // Its number. What `store` throws comes through: then the message was not added.
  add(message) {
    const messages = [...this.messages, { id: this.last + 1, message }];
    this.store(messages);
    this.messages = messages;
    this.last += 1;
    return this.last;
  }

  // Calls deliver(id, message), a promise or not, for one after the other until one is not taken (a false answer or an error, which
  // goes on); how many were taken. Who calls while it runs gets the same answer.
  send(deliver) {
    this.sending ??= this.sendAll(deliver).finally(() => { this.sending = undefined; });
    return this.sending;
  }

  async sendAll(deliver) {
    let count = 0;
    while (this.messages.length > 0 && await deliver(this.messages[0].id, this.messages[0].message)) {
      this.messages = this.messages.slice(1);
      count += 1;
      this.store(this.messages);
    }
    return count;
  }

  waiting() {
    return this.messages.length;
  }
}

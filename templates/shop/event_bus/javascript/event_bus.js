// Hands events to those who listen to their topic, whatever a listener does meanwhile. No queue: emit() calls them.
// A listener that is async is not waited for and has to deal with its own errors.
export class EventBus {
  constructor() {
    this.entries = new Map(); // id -> { topic, listener }, in the order they joined
    this.last = 0;
  }

  // The number of the listener, for off().
  on(topic, listener) {
    this.last += 1;
    this.entries.set(this.last, { topic, listener });
    return this.last;
  }

  // False: nobody has this number.
  off(id) {
    return this.entries.delete(id);
  }

  // Calls every listener of the topic; the errors they threw.
  emit(topic, event) {
    const errors = [];
    for (const [id, entry] of [...this.entries]) { // a listener may change the list
      if (entry.topic !== topic || !this.entries.has(id)) continue;
      try {
        entry.listener(event);
      } catch (error) {
        errors.push(error);
      }
    }
    return errors;
  }
}

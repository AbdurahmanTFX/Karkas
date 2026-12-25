// Goes back and forth through the states of a document.
//
// A state is kept as it is given and must not be changed afterwards: make a new object for a new state.
export class History {
  // `limit`: steps back that are possible.
  constructor(first, limit = 100) {
    this.limit = limit;
    this.states = [first];
    this.at = 0;
  }

  // The document changed to this.
  push(state) {
    this.states = [...this.states.slice(0, this.at + 1), state].slice(-this.limit - 1);
    this.at = this.states.length - 1;
  }

  // The state before, undefined when there is none.
  undo() {
    return this.go(this.at - 1);
  }

  // The state that was undone last, undefined when there is none.
  redo() {
    return this.go(this.at + 1);
  }

  // Of now.
  state() {
    return this.states[this.at];
  }

  go(to) {
    if (to < 0 || to >= this.states.length) return undefined;
    this.at = to;
    return this.states[to];
  }
}

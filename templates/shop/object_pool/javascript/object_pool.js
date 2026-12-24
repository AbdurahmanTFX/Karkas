// Keeps things that are dear to make for their next use.
export class ObjectPool {
  // At most `most` objects at a time. `make()` makes one, `clean(object)` makes a used one as new.
  constructor(most, make, clean) {
    this.most = most;
    this.make = make;
    this.clean = clean;
    this.free = [];
    this.used = new Set();
  }

  // Undefined: all are in use. An error of `make` goes on.
  take() {
    if (this.free.length === 0) {
      if (this.used.size >= this.most) return undefined;
      this.free.push(this.make());
    }
    const object = this.free.pop();
    this.used.add(object);
    return object;
  }

  // False: it is not one that was taken.
  give(object) {
    if (!this.used.delete(object)) return false;
    this.clean(object);
    this.free.push(object);
    return true;
  }

  // Objects made so far, in use or not.
  size() {
    return this.free.length + this.used.size;
  }
}

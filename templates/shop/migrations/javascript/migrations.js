// Brings stored data of an older version to today's one, step by step.
export class Migrations {
  // Functions: step n makes data of version n + 1 out of data of version n, a promise or not.
  constructor(steps) {
    this.steps = steps;
  }

  // The version the steps lead to.
  today() {
    return this.steps.length;
  }

  // The data of today's version. Calls save(version, data) after every step. An error of a step or of save goes on; what was saved
  // before it is good, and `data` of the caller was not changed.
  async run(version, data, save) {
    if (!(version >= 0 && version <= this.today())) throw new RangeError(`data of version ${version}, this program knows 0 to ${this.today()}`);
    for (let n = version; n < this.today(); n += 1) {
      data = await this.steps[n](structuredClone(data));
      await save(n + 1, data);
    }
    return data;
  }
}

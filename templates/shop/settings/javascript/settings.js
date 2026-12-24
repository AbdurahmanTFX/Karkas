// Holds the settings: only known names with values that fit, defaults for everything else. The file is JSON.
export class Settings {
  // { size: 12 }: a value has the type of its default. `fits` may ask more: { size: (size) => size > 0 }.
  constructor(defaults, fits = {}) {
    this.defaults = new Map(Object.entries(defaults));
    this.fits = new Map(Object.entries(fits));
    this.changed = new Map();
  }

  get(name) {
    return this.changed.has(name) ? this.changed.get(name) : this.defaults.get(name);
  }

  // False: refused, nothing changed.
  set(name, value) {
    if (!this.defaults.has(name) || kind(value) !== kind(this.defaults.get(name))) return false;
    if (this.fits.has(name) && !this.fits.get(name)(value)) return false;
    if (JSON.stringify(value) === JSON.stringify(this.defaults.get(name))) this.changed.delete(name);
    else this.changed.set(name, value);
    return true;
  }

  reset(name) {
    this.changed.delete(name);
  }

  // What was wrong, a text each. Settings `text` does not name get their defaults.
  load(text) {
    this.changed.clear();
    let entries;
    try {
      entries = JSON.parse(text);
    } catch (error) {
      return [`no JSON: ${error.message}`];
    }
    if (kind(entries) !== 'object') return ['no settings in it'];
    return Object.entries(entries).filter(([name, value]) => !this.set(name, value))
      .map(([name]) => `${name} ${this.defaults.has(name) ? 'has a value that does not fit' : 'is no setting'}`);
  }

  save() {
    return JSON.stringify(Object.fromEntries([...this.changed].sort(([a], [b]) => (a < b ? -1 : 1))), null, 2);
  }
}

// typeof with what it mixes up told apart.
function kind(value) {
  if (value === null || Number.isNaN(value)) return 'nothing';
  return Array.isArray(value) ? 'list' : typeof value;
}

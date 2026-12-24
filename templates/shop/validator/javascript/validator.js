// Checks a record (an object, say from JSON) against what its fields must be and tells everything that is wrong at once.
const KINDS = {
  text: (value) => typeof value === 'string',
  whole: Number.isInteger,
  number: Number.isFinite,
  yesNo: (value) => typeof value === 'boolean',
};

export class Validator {
  // { age: { kind: 'whole', least: 0, most: 150, required: false, test: (age) => age !== 13 } }
  // kind: text, whole, number or yesNo. least and most: of the number, of a text its length. Everything but `kind` may be left out; a
  // field is required unless it says otherwise. test: of our own, asked last.
  constructor(fields) {
    this.fields = new Map(Object.entries(fields));
  }

  // [{ field, code }] in the order of the fields, unknown fields last. code: missing | unknown | kind | small | large | form.
  check(record) {
    const problems = [];
    for (const [name, field] of this.fields) {
      const code = Object.hasOwn(record, name) ? wrong(field, record[name]) : field.required !== false && 'missing';
      if (code) problems.push({ field: name, code });
    }
    for (const name of Object.keys(record)) {
      if (!this.fields.has(name)) problems.push({ field: name, code: 'unknown' });
    }
    return problems;
  }
}

function wrong({ kind, least = -Infinity, most = Infinity, test = () => true }, value) {
  if (!KINDS[kind](value)) return 'kind';
  const size = kind === 'text' ? [...value].length : value; // letters, not halves of them
  if (size < least) return 'small';
  if (size > most) return 'large';
  return test(value) ? '' : 'form';
}

// Says the texts of the program in the language of the user, with values and plurals.
//
// { en: { saved: 'Saved {name}', files: { one: '{count} file', other: '{count} files' } }, ru: { ... } }
// A text with plural forms is an object of them: one, few, many, other. The value `count` chooses, by the rules of the language that
// come with JavaScript.
export class Messages {
  constructor(language, texts, fallback = 'en') {
    this.language = language;
    this.texts = texts;
    this.fallback = fallback;
  }

  say(key, values = {}) {
    const text = this.text(this.language, key, values) ?? this.text(this.fallback, key, values);
    if (text === undefined) return key;
    return text.replace(/\{([^{}]*)\}/g, (place, name) => (has(values, name) ? values[name] : place));
  }

  text(language, key, values) {
    const texts = has(this.texts, language) ? this.texts[language] : {};
    const text = has(texts, key) ? texts[key] : undefined;
    if (typeof text !== 'object') return text;
    if (values.count === undefined) return undefined;
    return text[new Intl.PluralRules(language).select(values.count)] ?? text.other;
  }
}

// Of its own or of its class. What every object has is no text: 'constructor'.
function has(object, name) {
  return Object.hasOwn(object, name) || (name in object && !(name in Object.prototype));
}

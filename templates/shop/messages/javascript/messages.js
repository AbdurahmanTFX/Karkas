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
    return text.replace(/\{([^{}]*)\}/g, (place, name) => (Object.hasOwn(values, name) ? values[name] : place));
  }

  text(language, key, values) {
    const text = this.texts[language]?.[key];
    if (typeof text !== 'object') return text;
    if (values.count === undefined) return undefined;
    return text[new Intl.PluralRules(language).select(values.count)] ?? text.other;
  }
}

// The same messages in two languages; Russian lacks one of them.
import { Messages } from '../messages.js';

const TEXTS = {
  en: { hello: 'Hello, {name}!', files: { one: '{count} file', other: '{count} files' }, beta: 'A trial version' },
  ru: { hello: 'Привет, {name}!', files: { one: '{count} файл', few: '{count} файла', many: '{count} файлов' } },
};
for (const language of ['en', 'ru']) {
  const texts = new Messages(language, TEXTS);
  console.log(texts.say('hello', { name: '{Ann}' }));
  console.log([1, 2, 5, 21].map((count) => texts.say('files', { count })).join(', '));
  console.log(texts.say('beta'), '/', texts.say('nobody.has.it'));
}

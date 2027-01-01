// A note is written, one change is taken back, the note is saved; then the program starts anew and finds it all.
// The blocks of the kit at work together: undo, save_file, settings, messages, search_index and event_bus.
import { mkdtempSync, rmSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { EventBus } from '../../event_bus/event_bus.js';
import { Messages } from '../../messages/messages.js';
import { load, save } from '../../save_file/save_file.js';
import { SearchIndex } from '../../search_index/search_index.js';
import { Settings } from '../../settings/settings.js';
import { History } from '../../undo/undo.js';

const TEXTS = {
  en: { saved: { one: '{name} is saved: {count} word', other: '{name} is saved: {count} words' } },
  ru: { saved: { one: '{name}: сохранено {count} слово', few: '{name}: сохранено {count} слова', many: '{name}: сохранено {count} слов', other: '{name}: сохранено {count} слова' } },
};

class Editor {
  constructor(folder) {
    this.folder = folder;
    this.settings = new Settings({ language: 'en', stepsBack: 100 }, { language: (language) => Object.hasOwn(TEXTS, language) });
    this.settings.load(load(join(folder, 'settings.json')) ?? '{}');
    this.status = '';
    this.index = new SearchIndex();
    this.told = new EventBus();
    this.told.on('saved', (note) => this.index.add(note.name, note.text));
    this.told.on('saved', (note) => this.saySaved(note));
  }

  open(name) {
    const text = load(join(this.folder, name)) ?? '';
    this.index.add(name, text);
    return new History(text, this.settings.get('stepsBack'));
  }

  save(name, document) {
    save(join(this.folder, name), document.state());
    this.told.emit('saved', { name, text: document.state() });
  }

  choose(setting, value) {
    if (this.settings.set(setting, value)) save(join(this.folder, 'settings.json'), this.settings.save());
  }

  saySaved({ name, text }) {
    this.status = new Messages(this.settings.get('language'), TEXTS).say('saved', { name, count: text.split(/\s+/).filter(Boolean).length });
  }
}

const folder = mkdtempSync(join(tmpdir(), 'editor-'));
try {
  const editor = new Editor(folder);
  editor.choose('language', 'ru');
  editor.choose('language', 'xx'); // nobody has these texts: it stays
  const note = editor.open('shopping');
  for (const text of ['Buy butter', 'Buy butter and bread', 'Buy butter and bread and tea']) note.push(text);
  const said = [];
  for (const step of [() => {}, () => note.undo()]) {
    step();
    editor.save('shopping', note);
    console.log(editor.status);
    said.push(`${editor.status}, tea: ${editor.index.find('tea').join()}`);
  }

  const again = new Editor(folder);
  const text = again.open('shopping').state();
  const found = ['bre', 'tea'].map((word) => again.index.find(word).join());
  console.log(`after a new start: '${text}', language ${again.settings.get('language')}, 'bre' is in '${found[0]}', 'tea' in '${found[1]}'`);
  const right = said.join('; ') === 'shopping: сохранено 6 слов, tea: shopping; shopping: сохранено 4 слова, tea: ' && text === 'Buy butter and bread' && again.settings.get('language') === 'ru' && found[0] === 'shopping' && found[1] === '';
  if (!right) throw new Error('these blocks do not fit together');
} finally {
  rmSync(folder, { recursive: true });
}

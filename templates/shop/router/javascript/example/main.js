// Four routes that are functions, and requests of every kind.
import { Router } from '../router.js';

const site = new Router();
site.add('GET', '/notes', () => 'the list of notes');
site.add('POST', '/notes', () => 'a new note is kept');
site.add('GET', '/notes/{id}', ({ id }) => `note ${id}`);
site.add('GET', '/notes/new', () => 'an empty form');
for (const [method, path] of [['GET', '/notes'], ['GET', '/notes/7'], ['GET', '/notes/new'], ['GET', '/notes/bread%20%26%20tea'], ['DELETE', '/notes'], ['GET', '/cats']]) {
  const { route, params, allowed } = site.find(method, path);
  if (route) console.log(method, path, '-> 200', route(params));
  else console.log(method, path, '->', allowed.length > 0 ? `405, there is ${allowed.join(', ')}` : 404);
}

// Saves a text so that a failure in the middle never costs the file that was there: it is written aside and put in place in one step.
//
// Aside is <path>.tmp, the file before stays as <path>.bak. For Node; a page has localStorage, which does this by itself.
import { copyFileSync, existsSync, readFileSync, renameSync, rmSync, writeFileSync } from 'node:fs';

// An error goes on, the file is as it was then.
export function save(path, text) {
  const aside = `${path}.tmp`;
  try {
    writeFileSync(aside, text, { flush: true }); // on the disk before it takes the place of the old one
    if (existsSync(path)) copyFileSync(path, `${path}.bak`);
    renameSync(aside, path);
  } catch (error) {
    try {
      rmSync(aside);
    } catch {
      // it is not there, or a folder of this name that is not ours
    }
    throw error;
  }
}

// The text; of the copy when the file is gone, unreadable or `good` says no to it (false or an error); undefined when neither will do.
export function load(path, good = () => true) {
  for (const name of [path, `${path}.bak`]) {
    try {
      const text = new TextDecoder('utf-8', { fatal: true, ignoreBOM: true }).decode(readFileSync(name));
      if (good(text)) return text;
    } catch {
      // the copy may still do
    }
  }
  return undefined;
}

// Makes and checks the text a password is stored as: Argon2id that comes with Node 24.7 and later, a new salt each time.
import { argon2, randomBytes, timingSafeEqual } from 'node:crypto';
import { promisify } from 'node:util';

const COST = 16; // 2 ** 16 KB, 64 MB, gone over PASSES times: some tenths of a second; the hash is as hard to guess as this is slow and large
const PASSES = 3;

export async function make(password, cost = COST) {
  const parts = { memory: 2 ** cost, passes: PASSES, parallelism: 1, salt: randomBytes(16) };
  return `$argon2id$v=19$m=${parts.memory},t=${PASSES},p=1$${text64(parts.salt)}$${text64(await hash(password, parts))}`;
}

// False for a stored text that is damaged as well.
export async function check(password, stored) {
  const parts = partsOf(stored);
  return parts !== null && timingSafeEqual(await hash(password, parts), parts.hash);
}

// True: make it anew when the password is at hand, that is after check() said yes.
export function outdated(stored, cost = COST) {
  const parts = partsOf(stored);
  return parts === null || parts.memory < 2 ** cost || parts.passes < PASSES;
}

function partsOf(stored) {
  const found = /^\$argon2id\$v=19\$m=(\d{1,7}),t=(\d\d?),p=(\d\d?)\$([A-Za-z0-9+/]{22})\$([A-Za-z0-9+/]{43})$/.exec(stored);
  if (!found) return null;
  const [memory, passes, parallelism] = found.slice(1, 4).map(Number);
  if (memory > 2 ** 20 || passes < 1 || passes > 20 || parallelism < 1 || parallelism > 16 || memory < 8 * parallelism) return null;
  return { memory, passes, parallelism, salt: Buffer.from(found[4], 'base64'), hash: Buffer.from(found[5], 'base64') };
}

function hash(password, { memory, passes, parallelism, salt }) {
  const message = password.normalize('NFKC'); // an accent can be typed as one sign or as two
  return promisify(argon2)('argon2id', { message, nonce: salt, memory, passes, parallelism, tagLength: 32 });
}

const text64 = (bytes) => bytes.toString('base64').replace(/=+$/, '');

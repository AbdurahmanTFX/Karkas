// Makes and checks the text a password is stored as: scrypt that comes with Node, a new salt each time.
import { randomBytes, scrypt, timingSafeEqual } from 'node:crypto';
import { promisify } from 'node:util';

const COST = 17; // 2 ** 17 blocks of 1 KB, about 0.3 s and 128 MB a password; the hash is as hard to guess as this is slow

export async function make(password, cost = COST) {
  const salt = randomBytes(16);
  return `scrypt$${cost}$${salt.toString('hex')}$${(await hash(password, salt, cost)).toString('hex')}`;
}

// False for a stored text that is damaged as well.
export async function check(password, stored) {
  const parts = partsOf(stored);
  return parts !== null && timingSafeEqual(await hash(password, parts.salt, parts.cost), parts.hash);
}

// True: make it anew when the password is at hand, that is after check() said yes.
export function outdated(stored, cost = COST) {
  const parts = partsOf(stored);
  return parts === null || parts.cost < cost;
}

function partsOf(stored) {
  const found = /^scrypt\$(\d\d?)\$([0-9a-f]{32})\$([0-9a-f]{64})$/.exec(stored);
  const cost = Number(found?.[1]);
  if (!(cost >= 1 && cost <= 20)) return null;
  return { cost, salt: Buffer.from(found[2], 'hex'), hash: Buffer.from(found[3], 'hex') };
}

function hash(password, salt, cost) {
  const text = password.normalize('NFKC'); // an accent can be typed as one sign or as two
  return promisify(scrypt)(text, salt, 32, { N: 2 ** cost, r: 8, p: 1, maxmem: 2 ** cost * 2048 });
}

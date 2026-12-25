// Switches a feature on for a share of the users, the same ones every time.
//
// Nothing about a user is stored: a number is computed from the flag and the user, the same one in the C++, Python and JavaScript of
// this block.
export class FeatureFlags {
  constructor() {
    this.shares = new Map();
  }

  // 0: off, 1: on for everybody, 0.1: for a tenth of the users.
  set(flag, share) {
    this.shares.set(flag, share);
  }

  enabled(flag, user = '') {
    return this.shares.has(flag) && place(flag, user) < this.shares.get(flag);
  }
}

// Where a user stands from 0 to 1 for this flag: FNV-1a, its bits mixed once more so that ann1 and ann2 stand apart.
function place(flag, user) {
  let h = 2166136261;
  for (const byte of new TextEncoder().encode(`${flag}/${user}`)) h = Math.imul(h ^ byte, 16777619);
  h = Math.imul(h ^ (h >>> 16), 2246822507);
  h = Math.imul(h ^ (h >>> 13), 3266489909);
  return ((h ^ (h >>> 16)) >>> 0) / 2 ** 32;
}

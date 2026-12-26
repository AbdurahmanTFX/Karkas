// A new page for more and more of a thousand users; whoever saw it once goes on seeing it.
import { FeatureFlags } from '../feature_flags.js';

const flags = new FeatureFlags();
const users = Array.from({ length: 1000 }, (_, n) => `user${n}`);
let before = [];
for (const share of [0, 0.1, 0.5, 1]) {
  flags.set('new_page', share);
  const now = users.filter((u) => flags.enabled('new_page', u));
  console.log(`share ${String(share).padEnd(4)} ${String(now.length).padStart(4)} users, ${before.filter((u) => !now.includes(u)).length} lost it`);
  before = now;
}
console.log('a flag nobody set:', flags.enabled('old_page', 'user1'));

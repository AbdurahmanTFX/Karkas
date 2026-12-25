// Gives a long sorted list out in pages that stay right while the list changes: the next page begins behind a key, not at a number.
const MOST = 100; // items on a page

// { items, next }; next: `after` of the next page, undefined on the last one.
// `items` sorted by key(item), small to large, another key for every item. `after`: the `next` of the page before, nothing for the first.
export function page(items, key, after, size = 20) {
  let first = 0;
  for (let end = items.length; after !== undefined && first < end;) {
    const middle = Math.floor((first + end) / 2);
    if (key(items[middle]) > after) end = middle;
    else first = middle + 1;
  }
  const last = first + Math.max(1, Math.min(size, MOST));
  const found = items.slice(first, last);
  return { items: found, next: last < items.length ? key(found.at(-1)) : undefined };
}

// Two places, three pages, and an entry that grows old.
import { Cache } from '../cache.js';

let now = 0;
const pages = new Cache(2, 60, () => now);
pages.put('home', '<h1>Home</h1>');
pages.put('news', '<h1>News</h1>');
console.log('home:', pages.get('home'));
pages.put('shop', '<h1>Shop</h1>');
console.log('news, which nobody asked for, had to go:', pages.get('news'));
console.log('kept:', pages.size());
now = 61;
console.log('home after a minute:', pages.get('home'), ' kept:', pages.size());

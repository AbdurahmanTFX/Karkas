// Three notes in two languages and a query that grows letter by letter.
import { SearchIndex } from '../search_index.js';

const notes = new SearchIndex();
notes.add('shopping', 'Bread, butter; and more BUTTER');
notes.add('recipe', 'Butter the bread, add cheese');
notes.add('ёлка', 'Купить ёлку и гирлянду');
for (const query of ['b', 'butter', 'butter bre', 'butter jam', 'ЁЛ']) console.log(`'${query}':`, notes.find(query));
notes.add('recipe', 'Boil an egg');
console.log("after the recipe changed 'cheese':", notes.find('cheese'), " 'egg':", notes.find('egg'));
notes.remove('shopping');
console.log("after shopping went 'butter':", notes.find('butter'));

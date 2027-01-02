---
for: builds or repairs one block, its code and its tests
edits: block
---
- Of your block read what the task needs. Of the blocks beside it only the functions named in your order: kk_code(block, name) gives one with its lines.
- Tests first: one for each guarantee, seen to fail, then the code. For a bug a test that fails because of it, then the repair of every way that
  leads to it: another caller, another order, another size.
- To the end: a function that returns nothing, a call left out "for later" and a test that checks nothing are not done.
- When it needs a new function, link or block, or another block has to change, stop and give back the lines of the card you would change. Do not
  build around it.
Give back: the files you changed, what the tests said, what you could not do, the bugs you noted, open questions. A few lines.

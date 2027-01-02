# A block for the library

A block of the library is a folder of text. Nothing in it is built or hidden, and one block does one thing. `karkas library pack <block>` makes the
folder out of a block of your project, `karkas shop check <node>` says what it lacks.

```
pager/
  node.ksl                    the card
  about.md, about.ru.md       the description
  python/pager.py             the code, a folder for each language: cpp, javascript, python ...
  python/tests/unit/test_pager.py
  python/example/main.py      a small program that uses it
  python.sqlite/pager.py      the same block on another base: its code, the tests of python hold for it too
```

## What comes from outside

Every library from outside stands on the card, for each variant that imports it:

```
install python.argon2 argon2-cffi 25.1.0 MIT import=argon2
install <variant> <name> <version> <licence> [import=<module>] [from=<address>]
```

- **One version, not a range.** Whoever takes the block gets what was tested.
- **The licence** is the name [spdx.org](https://spdx.org/licenses/) gives it. Code whose library is under GPL, AGPL, LGPL, MPL or the like
  is not offered to an AI and not found by a search without its name: such a library asks something of the whole program or of its changes. Whoever takes the
  block by its name is told what.
- `import=` is needed when the code imports another word than the name of the package.
- **What the build links is a library too**: a line `link cpp GSL GSL::gsl` needs its `install cpp GSL <version> <licence>`.
- What only runs the code is a plain line: `install javascript.argon2 Node 24.7+`.

`karkas shop check` reads the imports of the code, the tests and the example in Python, JavaScript, TypeScript and C++. One that the card does not
name is a refusal, with file and line. What comes with the language is no library.

`take` names other blocks it works with. They come along with it, and it is handed them as objects. It does not import them.

### A finished project behind a block

A whole program of the internet does not get into the library. The block is a thin layer over it, and the card says where it comes from:

```
install python marker-pdf 2.2.1 Apache-2.0 import=marker from=https://github.com/datalab-to/marker
```

## What a function gives back

A plain value needs no word: `text`, `bool`, `int`, `float`, `bytes`, `seconds`, a list of them. A common type (`karkas shop types`) is said with
`out <function> <type>`. Everything else needs a note, by the name of the answer or of the function:

```
fn      sign_in(name, password) -> answer
note    answer: { token, wait }: token opens the session, none = refused; wait above 0 = seconds until the next attempt
```

Without it: `sign_in gives answer: nobody says what is inside (note answer: { … })`.

A plain value that is not always there needs a note as well. Where the C++ gives `std::optional` and the card a plain `float`, the check says so:
`run gives float, in C++ nothing as well: nobody says when (note run: … )`. What no check sees is for whoever writes the card: what a function that is
handed over gets and has to answer, what the words of a setting mean, where the languages differ.

## A kit

A kit is a card without `@block`: it takes other blocks and has no code of its own. That they work together shows a program in
`<language>/example/`, in each language all of its blocks have code in. It uses every block of the kit and ends with an error when they do not fit
together. `karkas shop verify <kit>` runs it, and a new version of one of its blocks is tried by it.

## A variant of somebody else's block

A block of the library may be there in Python and on SQLite, and you need it on Redis. You may add that, whoever wrote the block:

```
karkas shop variant cache python.redis
karkas shop verify cache --base redis --write
karkas shop send cache --mine
```

The first command lays the block among your own blocks, with its next version and the folder of the variant in it. On a base it begins with the code the
language has already; it says what is left to write. The functions, the guarantees and the tests are those of the block: `python/tests` holds for
`python.redis` too. Another language brings its own tests and its own example. The languages are C++, Python and JavaScript:
only their tests can be measured.

- **Nothing else is touched.** The other files and the other lines of the card stay as they are. Yours are `variant python.redis by <you>`, the lines
  `base`, `install`, `link` and `checked` of your variant and a `right` the block did not ask for. Anything else is refused, with its name.
- **The author of the block is not asked**, a moderator is. The variant comes out as the next version of the block; your name stands beside the variant.
- **You may repair it later** in the same way. Nobody else may, but the author of the block. A new version of the author cannot leave it out.

## A new version

What was published is never changed. A repair or a new function gets the next `version`. A changed function is another block: whoever took the old one
relies on it.

`karkas shop verify <node>` measures the tests of the block with small wrong changes of its code. Then it runs the tests and the example of
every block that takes this one beside the new version, also of those that take it through others:

```
sessions 4 breaks what works with it, repair it or give it another name:
login python: the example fails with sessions 4
```

The tests of a block mostly work with stand-ins for its neighbours and know nothing of the real ones. So the example of a block that takes others
uses the real ones and ends with an error when they do not fit together; without that `karkas shop check` refuses the block. The neighbours lie
beside it: `blocks/login/example/main.py` and `blocks/sessions/sessions.py`.

Such a version is neither published nor signed. `--no-takers` leaves this out while you work on it. In a project `karkas shop renew` brings the new
version, and after `karkas approve` the tests of the blocks beside it run. It names those that have none.

## Functions nobody uses

A ready block brings more than one project needs. `karkas shop unused` names the functions that nothing in the project calls, and `karkas view <block>`
has the same line: `not used here: close_all(), size()`. A name that stands anywhere outside of a function counts as used, so not every idle
one is found. Nothing is deleted: a block with a function cut out is no more the one that was measured, and it gets no newer version.

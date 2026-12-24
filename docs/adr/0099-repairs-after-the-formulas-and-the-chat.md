# 0099 — Repairs after the formulas, the shop and the chat

Status: accepted, 2026-12-24 (amends ADR 0007, 0008, 0021, 0035, 0036, 0046, 0095, 0097, 0098)

## Context

While the formulas of parts, the shop, a model of one's own and the assistant of the chat were built, twenty errors were written down: tickets T-0009,
T-0010, T-0012, T-0013, T-0015 and places named in the reports. The user asked for all of them to be repaired. Most were plain errors (the commits of
2026-12-24 say what was wrong). This record holds the ones where a decision was taken. The four older tickets that were still open (T-0001, T-0004,
T-0005, T-0006) followed on the same day: points 18 to 21.

## Decision

1. **Macros in declarations are blanks to the reader of C and C++** (T-0012). C and C++ allow one type and one name before the parameters of a function, and one
   name after `class`. The words that are more are macros, whatever letters they have: `LIB_API int f(void)`, `int LIB_CALL f(void)`, `class LIB_API Ring`,
   `cairo_public void f (void)`, `XMLPUBFUN(int) XMLCALL f(void)`. They become blanks before the parser looks, so every line stays where it was. The code is
   never changed. On 6000 headers of a Linux system the places the parser cannot read went from 86,928 to 16,869; in 3 files there are more of them than before.
2. **An include is looked up once.** `karkas check` tried each include against the api and impl folder of every block; now one table holds the files below these
   folders by the path an include gives. Only a path that begins with `..` is still tried against each. A check after one edit of Karkas itself: 38 s before,
   12 s now (debug build).
3. **An index takes what another one has read** (`Index::take_facts`). `karkas spec review` and `karkas check --base` read a commit in a folder of their own, all of it
   anew. Now it takes the facts of every file that is the same from the index of the project. Definitions are read when somebody asks for them, not at the start.
4. **Values in strings are code** (`code_parts`). The small wrong changes that measure tests are tried in `${...}` and `{...}` of template strings and f-strings too; the
   words around them stay as they are.
5. **Python without pytest.** Where the test command starts pytest and the machine has none, Karkas runs the plain tests itself: functions, plain classes, unittest. A
   test that takes fixtures or parameters counts as "not run" and the run as not passed: green with tests that never ran would be a lie.
6. **A folder that may not be read is stepped over** by every walk through a project. It ended the walk before, so the files behind it were missing. In the
   sums and the copies of a trial it is an error: a trial must not lose files silently.
7. **An answer that was paid for is kept at once.** `karkas trial known` keeps each answer when it comes, and the allowed sum counts between files too. A connection that
   breaks does not ask the same questions again.
8. **An approved change stays approved** (T-0015). Its cards are written; `karkas change reject` refuses and says that another change takes it back.
9. **D09 looks at shared blocks** (T-0013) when a call names the namespace or the class of one: the card needs the `use` line. A bare name is still let through, as
   a shared block is for everybody.
10. **A dry run of a script** (`karkas edit --dry-run batch`, T-0009) works on a copy of the cards. Every line sees what the lines before it did, and nothing of the project is
    written.
11. **What the assistant gets holds every block once.** The state of the work comes beside the overview of the project and leaves out what stands there; of the top
    blocks only those are listed that the overview leaves out.
12. **An old yes is no yes to something new.** Words of the human count for a change only when the conversation had named that change by then and the program has not asked for
    it anew since. For a command only what they wrote last before the present message counts.
13. **Tables are text.** A table of an answer can be selected and copied like the text around it, with a tab between two cells. Each column is at least as wide as its
    longest word, and the rest of the room goes to the columns that need it. The tables of document pages follow the same rule, and there too each cell stands
    at the side its column names, also when another cell of the column needs several lines.
14. **Messages that wait are kept.** A window that closes writes them to `.karkas/cache/unsent.json`. The next one shows them as "Not sent" with Send and a way back into the
    box, and sends none of them by itself: days may have passed, and one of them may be an approval. Every open window keeps its own there, one window
    at a time writes the file.
15. **A sketch waits in the chat.** Approving one while the chat works puts it into the queue like a message; it is read when its turn comes. A second press
    says that the chat has it already. A level that has blocks goes by `karkas task --sketch` now, like `design --sketch` and `expand --sketch`, from the window
    and over MCP: the command reads what is drawn and marks it as given. A sketch that waits or was taken back stays a draft.
16. **The window watches only what the index reads.** It watched every folder but `.git` and those of builds. A log some program keeps writing in `.tool/` made it read all
    code of the project again after each line, for as long as that program ran. Hidden folders are other programs' own (`.venv`, `.obsidian`, `.idea`), only `.karkas` is ours.
    This one was found while the others were repaired.
17. **The project window tells what is really built.** Of imported C and C++ code without a CMakeLists.txt (one with a Makefile) it said that Karkas writes the CMake. Karkas
    writes none beside code it did not make, so the window asks for the commands that build, run and test it.
18. **The schema has a text of a size of its own** (T-0001, `theme::SchemaText`): 15 px at zoom 1, whatever the settings and the display ask for. Places, sizes set by
    hand, bends and sketches are in units of it. A larger text of the window is a larger zoom of the schema; menus and tips over the schema keep the text of
    the window. ADR 0008 has the details.
19. **Programs start one way on Windows** (T-0004). `base::run` goes through `win::Child` there, as everything else did, and not through reproc. What follows `/c` of cmd.exe
    goes as it is written; an argument with a quote gives a `.cmd` no second command; what a program has started ends with it when its time is over.
    A variable given to a program wins over the inherited one of the same name, on every system.
20. **A pinned tool has no root of its own** (T-0005): on Windows `\x`, `C:x` and `\\server\x` are no absolute paths and lead out of the project all the same.
21. **Code asks for its header** (T-0006). A block with C or C++ code in `impl/` and nothing declared in `api/` is an error, one D04 that names the functions of its card.
    Without code it is a design, as before (ADR 0007).

## Rejected

- A list of known macros, or the macros the project's headers define: a library's own header is often what is read, without the file that defines them.
- To read the errors of the parser and try again: it reports none for `LIB_API code f()`, it reads another function.
- To install pytest for the user: Karkas installs nothing into a project.
- Messages of a closed window that go out by themselves.
- To convert the places of blocks by the size of the text when they are read and written: the files do not say at which size they were saved.

## Consequences

- The facts of all C and C++ files are read once more after the update, as after each change of the reader.
- A word of a declaration the grammar would have understood may be hidden from the reader (point 1). It shows as a missing name on a card, never in the code.
- `karkas check` may give new D09 warnings: calls into shared blocks that no card names.
- A card that lists a file of a hidden folder (`files .storybook/main.js`) is still read; a change of that file alone shows with the next other change.
- A window of an older version and a newer `karkas` at work on one project read the index anew in turn, until the window is started again: each keeps the derived index
  in its own layout.
- A level that was arranged by hand at a text size other than 100 %, or on a display of another scale, lies farther apart than it did (below 100 %: closer), once.
- `karkas check` may give new D04 errors: C and C++ blocks whose header was never written. They did not build for anybody who includes them.
- Tests: 48 more (points 1 to 17); those of points 2 to 7 and a part of those of points 8, 10, 14 and 15 were built together with the repair, the others were watched failing before it.

# 0097 — A model of one's own for the formulas

Status: accepted

## Context

Writing the formula of a part is the one step of ADR 0095 that is paid for again with every change of the code. It is also the narrowest: the same question
each time, an answer of a few lines, a program that refuses a wrong one and says why. That is work for a small open model on a machine of one's own. The plan of
the user names what it takes: examples from a strong model, filtered by the tests, corrected by people; an answer held to a grammar; and it is taken only when the
search finds at most five points less by its formulas and they cost several times less.

## Decision

1. **Karkas trains nothing.** It gives what a trainer needs, holds the model to the form of the answer, and measures whether it may take the place of the other one. The training
   is done with any trainer that reads chats, where the machine and the money are. [own-model.md](../own-model.md) goes through it step by step.
2. **A lesson is the question the marker is asked, word for word, with the formula that stands on the card** (`karkas spec lessons <file>`). The project is taken back to
   where only the parts asked about before had a formula: neither its own nor those of its users are in the question, and a word of the dictionary is there only when a formula before it uses it or
   none does; the others come with the answer. Lines that got their numbers over the years are numbered as a first answer would number them. Every
   answer is given to the writer of the cards then, and what does not come back as it was is no lesson.
3. **Only what somebody vouches for.** By default every guarantee of a formula has to be trusted by its tests or by a human (`--trust test`); `human` takes only what a
   person confirmed, `code` everything. Left out with the reason: a formula behind its code, one that stands on a document (no code shows it), a part larger than a model gets to read.
   A line also says who wrote the formula last and which of ten folds the block belongs to: the parts of one block show each other's code, so they are learned from or checked with together.
4. **The answer is a text held to a JSON schema** (`[models.x] answers = "schema"`, provider `openai_compat`). An agent that has one tool then sends no tools: the request asks for
   `response_format` with the schema of the tool, the system text says the same schema with what its fields mean, and the text that comes back counts as the call. A refusal goes back as
   plain text. So what is sent is a system text, a question and an answer, the form every trainer knows, and no server has to turn it into a dialect of tool calls.
5. **The schema is cut to the part that is asked about.** A claim has the form of one of the predicates there are with as many words as it takes, the evidence is one of the functions
   of this part, `holds` and `gone` are lines its card has. What a schema cannot say stays with the program: whether a word is known, whether somebody relies on a
   guarantee that is left out.
6. **It is taken when that is shown, not when it looks like it** (`karkas spec accept`). Two copies of the project, each with the formulas of one model, answer the same questions
   (`karkas spec measure --json`). The difference of the hits among the first three has a 95 % interval (Newcombe 1998, for shares over the same questions); its lower end has to lie above minus five
   points, and a part has to cost a third or less. A model without a price counts as free, and that is said. `karkas spec mark --afresh` drops the formulas of a copy first: a
   model that sees the ones it is compared with would copy them.

## What the numbers mean

The rule was tried on made-up answers (4,000 series each). When the cheaper model really finds five points less it is taken in 2 to 4 of 100 series, as it should be. When it finds as
much, and the two disagree on every tenth question, it is taken in 33 of 100 series with 100 questions, in 76 with 300, in 97 with 600; when they disagree on every fifth, in 49 with 300 and 77 with 600.
Forty questions show nothing either way, and the command says how many would.

## Deviations from the plan, and why

- **A JSON schema instead of a GBNF or XGrammar text.** The marker answers in JSON and never writes a card, and llama.cpp, vLLM, Ollama and LM Studio make their grammar of the schema themselves.
- **No sample is marked by hand here.** A person looks through the lessons, or confirms guarantees in the window and takes `--trust human`. Corrections of a person are on the cards already, with `src=human`.
- **Nothing was trained.** That needs a machine or money, and the consent of whoever pays. What was checked is in progress.md.

## Consequences

- A lesson is a first answer about a part. Questions after a change ("G2 still holds") are not in the file; the history has no record of them.
- The file holds code of the project. It is written where one says and sent nowhere.
- Whether a model may learn from the answers of another one is up to the terms of whoever gave them. Karkas names the model beside each lesson and decides nothing.
- `[models.x] answers = "schema"` works for every question with one tool: the critic, the translator, the linker too. An agent with several tools calls them as before.

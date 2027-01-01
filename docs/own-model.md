# A model of your own for the formulas

> **Switched off for now** ([ADR 0128](adr/0128-the-agents-of-karkas-are-switched-off.md)): Karkas calls no model itself, so neither the strong nor the small one is asked.

The formula of a part (what it guarantees, what it relies on) is written by a model, and a program checks every answer. The question is always the same one, so a small open
model on your own machine can learn it from the formulas a better model wrote. Karkas prepares the lessons, holds the small model to the form of the answer, and measures
whether it is good enough. The training itself is done with a trainer of your choice. Why it is built like this: [ADR 0097](adr/0097-a-model-of-ones-own.md).

Nobody has trained such a model with Karkas yet. The steps before and after the training are checked; how good a small model gets is what step 6 tells you.

## 1. Formulas worth learning from

```
karkas spec mark              # a strong model writes the formulas ([roles] marker)
karkas spec tests             # which test runs which function
karkas spec link              # which test checks which guarantee
karkas spec mutants           # do these tests notice small wrong changes?
```

A guarantee whose tests notice them is trusted by its tests. You can confirm others yourself: a tick at the guarantee in the window (inspector, tab "Block", "Formal promises") or
`karkas spec holds <block:part> --human`. Correct what is wrong before you confirm it: your corrections are the best lessons.

## 2. The lessons

```
karkas spec lessons lessons.jsonl                 # formulas that tests or a human vouch for
karkas spec lessons lessons.jsonl --trust human   # only what a human confirmed
karkas spec lessons lessons.jsonl --trust code    # every formula that fits its code
```

The command asks no model and changes no card. It says how many lessons there are, whose model wrote the formulas, and what was left out and why. Each line is one lesson:

```json
{"messages": [{"role": "system", "content": "You write the FORMULA ..."},
              {"role": "user", "content": "Write the formula of the part lib.fse:table. ..."},
              {"role": "assistant", "content": "{\"gives\":[{\"claim\":\"builds(fse_table)\",\"evidence\":[\"build_table\"]}]}"}],
 "karkas": {"project": "lib", "part": "lib.fse:table", "trust": "test", "model": "...", "fold": 3}}
```

The question is, word for word, the one Karkas will ask. One project gives as many lessons as it has parts with a formula; put the files of several projects together.

- **Whose answers are these?** `karkas.model` names the model that wrote the formula. The terms of some providers forbid training another model on their answers. Read them first, or have
  the formulas written by an open model whose licence allows it.
- **The file holds your code.** Karkas sends it nowhere. A trainer in the cloud sees it.
- Look through twenty of them: `shuf -n 20 lessons.jsonl | jq -r '.messages[2].content'`.

## 3. A part for learning, a part for checking

The parts of one block show each other's code, so a block belongs to one side as a whole. `karkas.fold` (0 to 9) is the same for all its parts:

```
jq -c 'select(.karkas.fold <  9) | {messages}' lessons.jsonl > train.jsonl
jq -c 'select(.karkas.fold == 9) | {messages}' lessons.jsonl > check.jsonl
```

## 4. The training

Any trainer that takes chats in the `messages` form reads these files; the [SFTTrainer of TRL](https://huggingface.co/docs/trl/main/en/sft_trainer) is one, its form of the data is described
[here](https://huggingface.co/docs/trl/en/dataset_formats). The model has to take in a question and its answer whole. In this repository a question is 9,000 tokens on average, and `[spec] slice_tokens`
(40,000 by default) is the most a part gets. Set it lower when your model takes in less: larger parts are then neither among the lessons nor asked about, and both are said.

## 5. The model at work

Serve it with something that speaks the OpenAI API and can hold an answer to a JSON schema: [vLLM](https://docs.vllm.ai/en/latest/features/structured_outputs/),
[llama.cpp](https://github.com/ggml-org/llama.cpp/tree/master/grammars), [Ollama](https://docs.ollama.com/capabilities/structured-outputs) or
[LM Studio](https://lmstudio.ai/docs/advanced/structured-output). Then in `karkas.toml`:

```toml
[models.own]
provider = "openai_compat"
model    = "cards"                       # the name the server gives it
base_url = "http://127.0.0.1:8000/v1"
answers  = "schema"

[roles]
marker = "own"
```

With `answers = "schema"` the model is told of no tools. The server gets the schema of the answer, cut to the part that is asked about: the predicates there are, each with as many words as it takes, and
the functions of this part. A server that does not know `response_format` lets the model write freely; the program still checks every answer and sends a wrong one back.

## 6. Is it good enough?

Two copies of the project, the same questions, one model each. A question is a request whose place is known, for example from an old commit:

```json
[{"id": "q1", "text": "the last symbol is lost when the table is full", "formula": "repair: decodes(symbol) @full", "truth": ["lib.fse:table"]}]
```

```
git clone project with-own && cd with-own          # a clone starts without the runs of the other model, so each side has its own bill
karkas spec mark --afresh                          # its formulas go, the words stay, the small model writes all of them anew
karkas spec measure ../questions.json --json > ../own.json
cd ../project
karkas spec measure ../questions.json --json > ../strong.json
karkas spec accept ../strong.json ../own.json
```

`--afresh` matters: a model that saw the formulas it is compared with would copy them. Use it only in a copy, it drops what a human confirmed too. The words stay so that both copies understand
the same questions.

`accept` says how many questions both find among the first three places, how much the two differ with the uncertainty of that number, and what a part cost. The small model is accepted when it
is shown to find at most 5 points less (`--points`) and a part costs a third or less (`--times`). With forty questions nothing is shown. When the two disagree on every tenth
question, 300 questions are enough in three of four cases; when they disagree on every fifth, it takes 600.

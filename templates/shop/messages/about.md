# messages

## What it is for

Says the texts of a program in the language of its user: values stand in their places, and numbers get the right form of the word.

## How it works

Give it the texts of every language under the same keys. `say(key, values)` finds the text of the chosen language, puts the values where
`{name}` stands and returns it. A text with forms (one, few, many, other) is chosen by the value `count`. What a language lacks comes in the
fallback one; a key nobody has comes back itself, so a hole is seen and breaks nothing. A value is never read as a text with places.

In Python and JavaScript the forms are a dictionary under the key, in C++ an entry each: `files.one`, `files.other`. In Python the values are
named arguments, so none can be called `key`.

## Modes

None: it works in one way.

## Settings

| Name | Default | What it is |
|---|---|---|
| language | - | the language of the user: en, ru |
| texts | - | language, key, text |
| fallback | en | the language for what is missing |

## Example

The same three messages in English and in Russian, one of them missing in Russian.

## What it does not do

- It reads no files: read the texts from where you keep them and hand them over.
- In C++ and Python it knows the number forms of English, Russian, Ukrainian and Belarusian; another language gets the English ones. JavaScript knows all.
- It formats no dates and no numbers.

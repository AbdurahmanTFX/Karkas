# permissions

## What it is for

Answers one question: may this one do that. For a site with editors and readers, an office program with roles, an administration page.

## How it works

An action is a name with points: `notes.edit`. `grant(role, action)` allows it, `notes.*` allows everything under notes, `*` everything.
`revoke(role, action)` takes a grant back. `include(role, other)` gives a role all of another one; a user is a role too: `include("ann", "editor")`.
`exclude(role, other)` takes that role out again; what the role was granted itself or has through another one stays.
`can(role, action)` answers. Whatever nobody named is refused, and two roles never include each other.

## Modes

None: it works in one way.

## Settings

None.

## Example

A reader, an editor who is a reader too, and a user with one right more.

## What it does not do

- It stores nothing: grant the rights again at the start, from your own list.
- It has no "forbid": what is not granted is refused, and a grant of an included role cannot be taken away from one user.
- It does not know who somebody is: that is what a sign-in is for.

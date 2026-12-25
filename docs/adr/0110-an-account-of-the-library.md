# 0110 — The program is signed in to the library by a code on its page, and keeps a key of its own

Status: accepted, 2026-12-26 (C-0096 and C-0097, widens ADR 0107)

## Context

A block was handed in on the page of the library alone: make a file, sign in there, choose the file. The user asked for a button "Sign in" in the library while nobody is signed in, and for signing out and deleting the account in the settings. GitHub
and Google give a sign-in to a web page that holds a secret; a program on somebody's computer can hold none.

## Decision

1. **The page signs in, the program asks it** (the way of RFC 8628). `karkas shop login`, or the button, gets a code of eight letters, opens the page and shows the same code; whoever is signed in there compares the two and says yes. The program gets
   a key of its own. The code lives ten minutes and works once.
2. **The key says less than a sign-in on the page**: it hands blocks in, takes them back and asks what became of them. Whatever a moderator does, and the list of the sign-ins, needs the page. So a stolen file approves nothing.
3. **It lies in a file of the person alone**, `~/.config/karkas/library-account.json`, mode 600, with the address it is for; for another address it is nobody's. It is good for half a year; the server keeps only its sum. The window never reads
   it aloud: every request is `karkas shop ... --json`, the window reads what that says.
4. **The library of the window opens to whoever is signed in** (the user, later the same day; first it opened to everybody). Until then the list and the page show the way in and no block. The window looks at the file alone, so the library opens without the
   internet too. Where the address is switched off (`[shop] library = ""`) there is nobody to sign in to, and it is open. `karkas shop` and the agents ask for no account: they work with the blocks that lie on the computer.
5. **The settings have a page "Account"**: who is signed in, the name as an author, the blocks that were handed in with their state, sign out here or everywhere, delete the account. Deleting asks for the name to be typed. What was published stays
   without the person, as the page says too.

## Consequences

- The name of this computer is told to the page, so that one knows which sign-in to end. It is the name the system has; the page shows it to that person alone.
- A sign-in ended on the page is noticed at the next request: the file goes then.

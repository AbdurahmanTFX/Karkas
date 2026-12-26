# router

## What it is for

Finds what answers a request of a web server by its method and path, and takes `7` out of `/notes/7`.

## How it works

`add(method, pattern, route)` names a route; `{id}` in the pattern takes one part of the path. `find(method, path)` gives the route, the
parameters, decoded, and the methods this path has. A fixed part goes before a parameter whatever was added first: `/notes/new` is not a note
named "new". No route and no methods: answer 404; no route but other methods: answer 405 and name them. A route is any value, a function too; in
C++ it is `Router<Route>`.

## Modes

None: it works in one way.

## Settings

None.

## Example

Four routes that are functions, and requests of every kind.

## What it does not do

- It is no server: it opens no port and reads no request.
- It does not look at what follows "?" in an address: cut it off before.
- It has no patterns over several parts of a path.

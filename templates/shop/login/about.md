# login

## What it is for

Signs somebody in by name and password so that a stranger learns nothing: not whether a name exists, and not by the time an answer takes.

## How it works

It ties four things together; the blocks passwords, sessions and rate_limiter fit, and the accounts are yours. `sign_in(name, password)`
(`signIn` in JavaScript) gives an answer with a token or without one. No token and `wait` 0: name or password is wrong, say no more than that. No token
and `wait` above 0: too many attempts, so many seconds to wait, and no password was checked. A name counts without spaces around it and in small letters.

Attempts are counted by name alone: a stranger who knows a name can use them up, and its owner has to wait too. Where strangers reach the page, put a
second rate_limiter by address before it and give it fewer attempts than a name has and no higher rate, so that one address alone cannot shut an owner out:

```python
if by_address.take(address) > 0:  # RateLimiter(rate=1 / 60, burst=3), the one of the names: rate=1 / 60, burst=10
    return "too many attempts"
answer = login.sign_in(name, password)
```

## Modes

None: it works in one way.

## Settings

| Name | Default | What it is |
|---|---|---|
| find_account | - | name to the user and the stored password |
| check | - | `check` of passwords |
| open_session | - | `open` of sessions |
| wait | - | `take` of rate_limiter |
| nobody | - | a stored password nobody knows, made by `make` as all others are |

## Example

With the blocks passwords, sessions and rate_limiter beside it: a right password, a wrong one, a name nobody has, too many attempts.

## What it does not do

- It registers nobody and sends no letters for a forgotten password.
- It has no second factor.
- It knows no addresses: the limit by address is yours to put before it.
- In C++ it makes only ASCII letters small: bring other names to one form before.

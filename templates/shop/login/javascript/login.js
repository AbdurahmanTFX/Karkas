// Opens a session for the right name and password and tells a stranger nothing. Names are kept in lower case.
export class Login {
  // What a sign-in needs from others, each may answer with a promise; the blocks of the shop fit.
  // findAccount(name)       { user, stored }, nothing when nobody has this name
  // check(password, stored) the one of passwords
  // openSession(user)       the token, of Sessions
  // wait(name)              seconds until the next attempt, 0: go on; take() of RateLimiter
  // nobody                  a stored password nobody knows, made as the others are: an unknown name takes as long as a known one
  constructor({ findAccount, check, openSession, wait, nobody }) {
    Object.assign(this, { findAccount, check, openSession, wait, nobody });
  }

  // { token, wait }. No token: refused; wait > 0: too many attempts, so many seconds to wait; 0: name or password is wrong.
  async signIn(name, password) {
    const knownAs = name.trim().toLowerCase();
    const wait = await this.wait(knownAs);
    if (wait > 0) return { token: undefined, wait };
    const account = await this.findAccount(knownAs);
    const right = await this.check(password, account ? account.stored : this.nobody); // also for nobody: the time tells nothing
    if (!account || !right) return { token: undefined, wait: 0 };
    return { token: await this.openSession(account.user), wait: 0 };
  }
}

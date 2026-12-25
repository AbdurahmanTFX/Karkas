// Remembers who is signed in by a random token, for a limited time. In memory.
const steadySeconds = () => performance.now() / 1000;
const randomToken = () => [...crypto.getRandomValues(new Uint8Array(32))].map((byte) => byte.toString(16).padStart(2, '0')).join('');

export class Sessions {
  // A session ends `idle` seconds after its last use and `longest` seconds after it was opened.
  constructor(idle, longest, clock = steadySeconds, tokens = randomToken) {
    this.idle = idle;
    this.longest = longest;
    this.clock = clock;
    this.tokens = tokens;
    this.sessions = new Map(); // token -> { user, opened, used }
  }

  // The token.
  open(user) {
    for (const [token, session] of this.sessions) {
      if (this.ended(session)) this.sessions.delete(token);
    }
    let token = this.tokens();
    while (this.sessions.has(token)) token = this.tokens();
    const now = this.clock();
    this.sessions.set(token, { user, opened: now, used: now });
    return token;
  }

  // The user, undefined when no such session is open. Counts as a use.
  find(token) {
    const session = this.sessions.get(token);
    if (!session) return undefined;
    if (this.ended(session)) {
      this.sessions.delete(token);
      return undefined;
    }
    session.used = this.clock();
    return session.user;
  }

  close(token) {
    return this.sessions.delete(token);
  }

  // How many there were.
  closeAll(user) {
    const tokens = [...this.sessions].filter(([, session]) => session.user === user).map(([token]) => token);
    for (const token of tokens) this.sessions.delete(token);
    return tokens.length;
  }

  size() {
    return this.sessions.size;
  }

  ended(session) {
    const now = this.clock();
    return now >= session.used + this.idle || now >= session.opened + this.longest;
  }
}

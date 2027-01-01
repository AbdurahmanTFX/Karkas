// Says who may do what: a role may do what was granted to it and to the roles it includes.
//
// A user is a role too: include('ann', 'editor'). In a page this only hides what the server refuses anyway.
export class Permissions {
  constructor() {
    this.granted = new Map(); // role -> actions
    this.included = new Map(); // role -> roles
  }

  // 'notes.edit', 'notes.*' for all under notes, '*' for all.
  grant(role, action) {
    if (!this.granted.has(role)) this.granted.set(role, new Set());
    this.granted.get(role).add(action);
  }

  // False: it was not granted.
  revoke(role, action) {
    return this.granted.get(role)?.delete(action) ?? false;
  }

  // False: `other` includes `role` already.
  include(role, other) {
    if (this.reaches(other, role)) return false;
    if (!this.included.has(role)) this.included.set(role, new Set());
    this.included.get(role).add(other);
    return true;
  }

  // False: it was not included, at most a role that is included includes it.
  exclude(role, other) {
    return this.included.get(role)?.delete(other) ?? false;
  }

  can(role, action) {
    const words = action.split('.');
    const names = [action, '*', ...words.slice(1).map((_, n) => `${words.slice(0, n + 1).join('.')}.*`)];
    return names.some((name) => this.granted.get(role)?.has(name))
      || [...this.included.get(role) ?? []].some((other) => this.can(other, action));
  }

  reaches(from, to) {
    return from === to || [...this.included.get(from) ?? []].some((next) => this.reaches(next, to));
  }
}

// Finds what answers a request by its method and path and takes the path apart.
export class Router {
  constructor() {
    this.entries = []; // { method, parts, route }
  }

  // '/notes/{id}': {id} takes one part of the path.
  add(method, pattern, route) {
    this.entries.push({ method, parts: pattern.split('/'), route });
  }

  // { route, params: { id: '7' }, allowed: the methods this path has }. No route: 405 when `allowed` has methods, else 404.
  // `path` is without what follows '?'.
  find(method, path) {
    const parts = path.split('/').map(decoded);
    const fitting = this.entries.filter((entry) => fits(entry.parts, parts));
    const allowed = [...new Set(fitting.map((entry) => entry.method))];
    const [best] = fitting.filter((entry) => entry.method === method).sort((a, b) => closer(a.parts, b.parts));
    if (!best) return { route: undefined, params: {}, allowed };
    const params = Object.fromEntries(best.parts.flatMap((want, i) => (nameOf(want) ? [[nameOf(want), parts[i]]] : [])));
    return { route: best.route, params, allowed };
  }
}

function decoded(part) {
  try {
    return decodeURIComponent(part);
  } catch {
    return part;
  }
}

const nameOf = (part) => /^\{(.+)\}$/.exec(part)?.[1];
const fits = (pattern, parts) => pattern.length === parts.length
  && pattern.every((want, i) => (nameOf(want) ? parts[i] !== '' : want === parts[i]));

// Below 0 when a has a fixed part where b has the first parameter that a has not.
function closer(a, b) {
  const at = a.findIndex((part, i) => Boolean(nameOf(part)) !== Boolean(nameOf(b[i])));
  if (at < 0) return 0;
  return nameOf(a[at]) ? 1 : -1;
}

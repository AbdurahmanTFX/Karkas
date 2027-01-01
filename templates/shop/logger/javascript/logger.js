// Writes what happened as one line a message, without secrets, and keeps the last lines at hand.
const LEVELS = ['debug', 'info', 'warn', 'error'];
const rank = (level) => {
  if (!LEVELS.includes(level)) throw new RangeError(`a level is ${LEVELS.join(', ')}, not ${level}`);
  return LEVELS.indexOf(level);
};
const utcTime = () => `${new Date().toISOString().slice(0, 19)}Z`;

export class Logger {
  // `sink(line)` writes a line, `level` is the least that reaches it. `keep` lines of every level stay at hand. The value of a field is
  // hidden when its name contains one of `secrets`, in big letters or small ones.
  constructor(sink, { level = 'info', keep = 100, secrets = ['password', 'secret', 'token', 'key'], now = utcTime } = {}) {
    this.sink = sink;
    this.level = rank(level);
    this.keep = keep;
    this.secrets = secrets.map((word) => word.toLowerCase());
    this.now = now;
    this.lines = [];
  }

  log(level, message, fields = {}) {
    let line = `${this.now()} ${level} ${oneLine(message)}`;
    for (const [name, value] of Object.entries(fields)) {
      const hidden = this.secrets.some((word) => name.toLowerCase().includes(word));
      line += ` ${valueText(name)}=${hidden ? '***' : valueText(value)}`;
    }
    this.lines.push(line);
    if (this.lines.length > this.keep) this.lines.shift();
    if (rank(level) < this.level) return;
    try {
      this.sink(line)?.catch?.(() => {}); // an async one fails later
    } catch {
      // a full disk is no reason to stop the program; last() still has the line
    }
  }

  // The lines at hand, the oldest first.
  last() {
    return [...this.lines];
  }
}

function oneLine(text) {
  return String(text).replaceAll('\n', '\\n').replace(/[\x00-\x1f\x7f\x85\u2028\u2029]/g, ' ');
}

// Of a field or its name: in quotes when its end could not be seen without them.
function valueText(value) {
  const line = oneLine(value);
  return /^[^ "=]+$/.test(line) ? line : `"${line.replaceAll('"', '\\"')}"`;
}

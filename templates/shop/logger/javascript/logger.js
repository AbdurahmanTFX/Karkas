// Writes what happened as one line a message, without secrets, and keeps the last lines at hand.
const LEVELS = ['debug', 'info', 'warn', 'error'];
const utcTime = () => `${new Date().toISOString().slice(0, 19)}Z`;

export class Logger {
  // `sink(line)` writes a line, `level` is the least that reaches it. `keep` lines of every level stay at hand. The value of a field is
  // hidden when its name contains one of `secrets`.
  constructor(sink, { level = 'info', keep = 100, secrets = ['password', 'secret', 'token', 'key'], now = utcTime } = {}) {
    this.sink = sink;
    this.level = LEVELS.indexOf(level);
    this.keep = keep;
    this.secrets = secrets;
    this.now = now;
    this.lines = [];
  }

  log(level, message, fields = {}) {
    let line = `${this.now()} ${level} ${oneLine(message)}`;
    for (const [name, value] of Object.entries(fields)) {
      const hidden = this.secrets.some((word) => name.toLowerCase().includes(word));
      line += ` ${name}=${hidden ? '***' : valueText(value)}`;
    }
    this.lines.push(line);
    if (this.lines.length > this.keep) this.lines.shift();
    if (LEVELS.indexOf(level) < this.level) return;
    try {
      this.sink(line);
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

// In quotes when its end could not be seen without them.
function valueText(value) {
  const line = oneLine(value);
  return /^[^ "=]+$/.test(line) ? line : `"${line.replaceAll('"', '\\"')}"`;
}

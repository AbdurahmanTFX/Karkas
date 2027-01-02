// The tests of a project by node:test one at a time (docs/adr/0095).
//
// list [<file or folder>...]   prints their names, one a line: <file> > <suite> > <test>
// run <test> <out>             runs one and writes the lines it ran as lcov
import { spawnSync } from 'node:child_process';
import { realpathSync } from 'node:fs';
import { relative, sep } from 'node:path';
import { fileURLToPath } from 'node:url';

const HERE = fileURLToPath(import.meta.url);
const [MAJOR, MINOR] = process.versions.node.split('.').map(Number);

function node(...args) {
  // A test that is run by another run of node:test would report to that one.
  const env = { ...process.env, NO_COLOR: '1' };
  delete env.NODE_TEST_CONTEXT;
  delete env.FORCE_COLOR;
  // What node was given beside this script (--import ./setup.js) belongs to the tests.
  return spawnSync(process.execPath, [...process.execArgv, '--test', ...args], { encoding: 'utf8', env, maxBuffer: 1 << 28 });
}

// The reporter of `list`: a suite says its tests, what runs inside of a test belongs to it.
export default async function* names(source) {
  const open = new Map(); // file -> the tests of each depth that wait for the suite around them
  for await (const { type, data } of source) {
    if ((type !== 'test:pass' && type !== 'test:fail') || !data.file) continue;
    const depths = open.get(data.file) ?? [];
    open.set(data.file, depths);
    const inner = depths[data.nesting + 1] ?? [];
    depths[data.nesting + 1] = [];
    const own = data.details?.type === 'suite' ? inner.map((name) => `${data.name} > ${name}`) : [data.name];
    (depths[data.nesting] ??= []).push(...own);
  }
  for (const [file, depths] of open) {
    for (const name of depths[0] ?? []) yield `${relative(realpathSync(process.cwd()), file).split(sep).join('/')} > ${name.replace(/\s+/g, ' ')}\n`;
  }
}

function run(test, out) {
  const [file, ...names] = test.split(' > ');
  const words = names.map((name) => name.replace(/[.*+?^${}()|[\]\\/]/g, '\\$&').replace(/ /g, '\\s+'));
  // Before Node 22 a pattern is compared with the name of the test alone.
  const pattern = MAJOR < 22 ? words.at(-1) : words.join('(?: > | )');
  const all = MAJOR > 22 || (MAJOR === 22 && MINOR >= 5) ? ['--test-coverage-exclude=node_modules/**'] : []; // the file of the test too
  const r = node(`--test-name-pattern=/^${pattern}$/`, '--experimental-test-coverage', ...all, '--test-reporter=lcov', `--test-reporter-destination=${out}`,
    '--test-reporter=spec', '--test-reporter-destination=stdout', file);
  process.stdout.write(r.stdout + r.stderr);
  // Where no name fits, the file itself is the one test that passes.
  const nothing = r.stdout.split('\n').some((line) => line.slice(2).startsWith(`${file} (`));
  return r.status === 0 && !nothing ? 0 : 1;
}

if (process.argv[1] && realpathSync(process.argv[1]) === realpathSync(HERE)) {
  const [what, ...args] = process.argv.slice(2);
  if (what === 'run') process.exit(run(args[0], args[1]));
  const r = node(`--test-reporter=${import.meta.url}`, '--test-reporter-destination=stdout', ...args);
  process.stdout.write(r.stdout);
  if (!r.stdout) process.stderr.write(r.stderr);
  process.exit(r.stdout ? 0 : r.status);
}

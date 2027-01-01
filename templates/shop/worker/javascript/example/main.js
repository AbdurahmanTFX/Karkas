// Every ten seconds a report is made and sent. Making one fails for a moment now and then, and for a while the receiver does not answer.
// The blocks of the kit at work together: scheduler, job_queue, retry, circuit_breaker, outbox and logger. The example has its own clock.
import { CircuitBreaker } from '../../circuit_breaker/circuit_breaker.js';
import { JobQueue } from '../../job_queue/job_queue.js';
import { Logger } from '../../logger/logger.js';
import { Outbox } from '../../outbox/outbox.js';
import { retry } from '../../retry/retry.js';
import { Scheduler } from '../../scheduler/scheduler.js';

let now = 0;
const clock = () => now;
let disk = []; // what a file would hold
const received = [];
let askedInVain = 0;
let made = 0;
let kept = 0; // jobs the queue still knew when they were done
let fullest = 0; // letters on the disk at most
const written = []; // the lines of the log

function sink(text) {
  written.push(text);
  console.log(text);
}

const log = new Logger(sink, { now: () => `${now} s` });
const timers = new Scheduler(clock);
const jobs = new JobQueue(3, 60, clock); // attempts a job, seconds to answer
const line = new CircuitBreaker(2, 30, clock);
const letters = new Outbox((messages) => { disk = messages; });

async function receiver(message) {
  if (now >= 20 && now < 70) {
    askedInVain += 1;
    throw new Error('no answer');
  }
  received.push(message);
}

async function deliver(id, message) {
  if (!line.allow()) return false;
  try {
    await receiver(message);
  } catch (error) {
    line.failure();
    log.log('warn', 'not sent', { id, why: error.message, token: 'abc' });
    return false;
  }
  line.success();
  log.log('info', 'sent', { id, waiting: letters.waiting() - 1 });
  return true;
}

function make({ job }) {
  let calls = 0;
  return retry(() => {
    calls += 1;
    if (calls === 1 && /[25]$/.test(job)) throw new Error('the disk is busy');
    return `${job} is made`;
  }, { attempts: 3, sleep: () => {} });
}

timers.every(10, () => {
  made += 1;
  jobs.add(`report ${made}`);
});
for (let looks = 0; now < 120 && looks < 100; looks += 1) {
  const sleep = timers.run();
  for (let job = jobs.take(); job; job = jobs.take()) {
    letters.add(await make(job));
    if (jobs.done(job)) kept += 1;
    fullest = Math.max(fullest, disk.length);
  }
  await letters.send(deliver);
  now += sleep;
}

console.log(`${received.length} reports came, ${askedInVain} calls got no answer, ${jobs.size()} jobs and ${letters.waiting()} letters are left`);
const expected = Array.from({ length: 11 }, (_, n) => `report ${n + 1} is made`);
const lines = (word) => written.filter((text) => text.includes(word)).length;
const right = received.join() === expected.join() && askedInVain === 3 && kept === 11 && fullest === 8 && jobs.size() + letters.waiting() + disk.length === 0
  && log.last().join() === written.join() && lines(' info sent ') === 11 && lines('why="no answer" token=***') === 3 && lines('abc') === 0;
if (!right) throw new Error('these blocks do not fit together');

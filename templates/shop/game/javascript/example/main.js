// An arcade without a picture: every two seconds an enemy comes, twice a second the player shoots, the score is saved at the end.
// The blocks of the kit at work together: fixed_step, scheduler, object_pool, event_bus, state_machine and save_file.
import { mkdtempSync, rmSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { EventBus } from '../../event_bus/event_bus.js';
import { FixedStep } from '../../fixed_step/fixed_step.js';
import { ObjectPool } from '../../object_pool/object_pool.js';
import { load, save } from '../../save_file/save_file.js';
import { Scheduler } from '../../scheduler/scheduler.js';
import { StateMachine } from '../../state_machine/state_machine.js';

const STEP = 0.125; // seconds
const TABLE = { menu: { start: 'play' }, play: { pause: 'pause', end: 'over' }, pause: { 'go on': 'play' } };

class Game {
  constructor(file) {
    this.time = 0; // of the game: it stands still in a pause, and so do the timers
    this.score = 0;
    this.seen = []; // what happened when
    this.missed = 0; // no shot was free
    this.enemies = []; // their heights
    this.shots = [];
    this.steps = new FixedStep(STEP);
    this.pool = new ObjectPool(2, () => ({ height: 0 }), (shot) => { shot.height = 0; });
    this.told = new EventBus();
    this.told.on('hit', (points) => this.count(points));
    this.told.on('over', (score) => save(file, String(score)));
    this.state = new StateMachine('menu', TABLE, (from, event, to) => this.changed(from, to));
    this.timers = new Scheduler(() => this.time);
    this.timers.every(0.5, () => this.shoot());
    this.timers.every(2, () => this.enemies.push(4));
    this.timers.at(9, () => this.state.fire('end'));
  }

  frame(seconds) {
    if (this.state.state() !== 'play') return;
    for (let n = this.steps.advance(seconds); n > 0; n -= 1) this.step();
  }

  step() {
    this.time += STEP;
    this.timers.run();
    for (const shot of [...this.shots]) {
      shot.height += 8 * STEP;
      const hit = this.enemies.length > 0 && shot.height >= this.enemies[0];
      if (hit) {
        this.enemies.shift();
        this.told.emit('hit', 10);
      }
      if (hit || shot.height > 10) {
        this.shots.splice(this.shots.indexOf(shot), 1);
        this.pool.give(shot);
      }
    }
  }

  shoot() {
    const shot = this.pool.take();
    if (shot) this.shots.push(shot);
    else this.missed += 1; // all of them are in the air
  }

  count(points) {
    this.score += points;
    this.seen.push(`${this.time} hit`);
    console.log(`${this.time.toFixed(3)} s: hit, ${this.score} points`);
  }

  changed(from, to) {
    this.seen.push(`${this.time} ${to}`);
    console.log(`${this.time.toFixed(3)} s: ${from} -> ${to}`);
    if (to === 'over') this.told.emit('over', this.score);
  }
}

const folder = mkdtempSync(join(tmpdir(), 'game-'));
try {
  const file = join(folder, 'score.txt');
  const game = new Game(file);
  const early = game.state.fire('go on'); // there is no game yet: it is refused
  game.state.fire('start');
  let played = 0;
  for (let frames = 1; game.state.state() !== 'over' && frames < 1000; frames += 1) {
    if (frames === 60) game.state.fire('pause');
    if (frames === 90) game.state.fire('go on');
    const seconds = 0.015 * (1 + frames % 5); // no two frames in a row take the same time
    if (game.state.state() === 'play') played += seconds;
    game.frame(seconds);
  }
  const saved = load(file);
  console.log(`saved: ${saved} points, ${game.pool.size()} shots were ever made, ${game.missed} times none was free`);
  const right = !early && saved === '40' && game.seen.join() === '0 play,2 hit,2.625 pause,2.625 play,4 hit,6 hit,8 hit,9 over'
    && game.pool.size() === 2 && game.missed === 5 && played >= game.time && played - game.time < STEP;
  if (!right) throw new Error('these blocks do not fit together');
} finally {
  rmSync(folder, { recursive: true });
}

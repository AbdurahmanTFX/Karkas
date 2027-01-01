"""An arcade without a picture: every two seconds an enemy comes, twice a second the player shoots, the score is saved at the end.

The blocks of the kit at work together: fixed_step, scheduler, object_pool, event_bus, state_machine and save_file.
"""
import pathlib
import sys
import tempfile

for block in ("event_bus", "fixed_step", "object_pool", "save_file", "scheduler", "state_machine"):
    sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[2] / block))
import save_file  # noqa: E402
from event_bus import EventBus  # noqa: E402
from fixed_step import FixedStep  # noqa: E402
from object_pool import ObjectPool  # noqa: E402
from scheduler import Scheduler  # noqa: E402
from state_machine import StateMachine  # noqa: E402

STEP = 0.125  # seconds


class Shot:
    height = 0.0


def clean(shot):
    shot.height = 0.0


class Game:
    def __init__(self, file):
        self.time = 0.0  # of the game: it stands still in a pause, and so do the timers
        self.score = 0
        self.seen = []  # what happened when
        self.missed = 0  # no shot was free
        self.enemies = []  # their heights
        self.shots = []
        self.steps = FixedStep(STEP)
        self.pool = ObjectPool(2, Shot, clean)
        self.told = EventBus()
        self.told.on("hit", self.count)
        self.told.on("over", lambda score: save_file.save(file, str(score)))
        self.state = StateMachine("menu", {("menu", "start"): "play", ("play", "pause"): "pause", ("pause", "go on"): "play", ("play", "end"): "over"}, self.changed)
        self.timers = Scheduler(lambda: self.time)
        self.timers.every(0.5, self.shoot)
        self.timers.every(2, lambda: self.enemies.append(4.0))
        self.timers.at(9, lambda: self.state.fire("end"))

    def frame(self, seconds):
        if self.state.state() == "play":
            for _ in range(self.steps.advance(seconds)):
                self.step()

    def step(self):
        self.time += STEP
        self.timers.run()
        for shot in list(self.shots):
            shot.height += 8 * STEP
            hit = self.enemies and shot.height >= self.enemies[0]
            if hit:
                self.enemies.pop(0)
                self.told.emit("hit", 10)
            if hit or shot.height > 10:
                self.shots.remove(shot)
                self.pool.give(shot)

    def shoot(self):
        shot = self.pool.take()
        if shot is None:  # all of them are in the air
            self.missed += 1
        else:
            self.shots.append(shot)

    def count(self, points):
        self.score += points
        self.seen.append((self.time, "hit"))
        print(f"{self.time:6.3f} s: hit, {self.score} points")

    def changed(self, old, event, new):
        self.seen.append((self.time, new))
        print(f"{self.time:6.3f} s: {old} -> {new}")
        if new == "over":
            self.told.emit("over", self.score)


with tempfile.TemporaryDirectory() as folder:
    file = pathlib.Path(folder) / "score.txt"
    game = Game(file)
    early = game.state.fire("go on")  # there is no game yet: it is refused
    game.state.fire("start")
    frames, played = 0, 0.0
    while game.state.state() != "over" and frames < 1000:
        frames += 1
        if frames == 60:
            game.state.fire("pause")
        if frames == 90:
            game.state.fire("go on")
        seconds = 0.015 * (1 + frames % 5)  # no two frames in a row take the same time
        if game.state.state() == "play":
            played += seconds
        game.frame(seconds)
    saved = save_file.load(file)
print(f"saved: {saved} points, {game.pool.size()} shots were ever made, {game.missed} times none was free")
expected = [(0, "play"), (2, "hit"), (2.625, "pause"), (2.625, "play"), (4, "hit"), (6, "hit"), (8, "hit"), (9, "over")]
if early or (saved, game.seen, game.pool.size(), game.missed) != ("40", expected, 2, 5) or not 0 <= played - game.time < STEP:
    sys.exit("these blocks do not fit together")

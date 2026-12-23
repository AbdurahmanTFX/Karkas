"""Brings stored data of an older version to today's one, step by step."""
import copy


class Migrations:
    def __init__(self, steps):
        """Functions: step n makes data of version n + 1 out of data of version n."""
        self._steps = steps

    def today(self):
        """The version the steps lead to."""
        return len(self._steps)

    def run(self, version, data, save):
        """The data of today's version. Calls save(version, data) after every step. An error of a step or of save goes on; what was
        saved before it is good, and `data` of the caller was not changed."""
        if not 0 <= version <= self.today():
            raise ValueError(f"data of version {version}, this program knows 0 to {self.today()}")
        for step in self._steps[version:]:
            data = step(copy.deepcopy(data))
            version += 1
            save(version, data)
        return data

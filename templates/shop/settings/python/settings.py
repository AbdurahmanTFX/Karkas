"""Holds the settings: only known names with values that fit, defaults for everything else. No locks. The file is JSON."""
import json


class Settings:
    def __init__(self, defaults, fits=None):
        """{"size": 12}: a value has the type of its default. `fits` may ask more: {"size": lambda size: size > 0}."""
        self._defaults = defaults
        self._fits = fits or {}
        self._set = {}

    def get(self, name):
        return self._set.get(name, self._defaults.get(name))

    def set(self, name, value):
        """False: refused, nothing changed."""
        if name not in self._defaults or type(value) is not type(self._defaults[name]):
            return False
        if name in self._fits and not self._fits[name](value):
            return False
        self._set[name] = value
        if value == self._defaults[name]:
            del self._set[name]
        return True

    def reset(self, name):
        self._set.pop(name, None)

    def load(self, text):
        """What was wrong, a text each. Settings `text` does not name get their defaults."""
        self._set = {}
        try:
            entries = json.loads(text)
        except ValueError as error:
            return [f"no JSON: {error}"]
        if not isinstance(entries, dict):
            return ["no settings in it"]
        return [f"{name} has a value that does not fit" if name in self._defaults else f"{name} is no setting"
                for name, value in entries.items() if not self.set(name, value)]

    def save(self):
        return json.dumps(self._set, indent=2, ensure_ascii=False, sort_keys=True)

"""Says the texts of the program in the language of the user, with values and plurals.

{"en": {"saved": "Saved {name}", "files": {"one": "{count} file", "other": "{count} files"}}, "ru": {...}}
A text with plural forms is a dict of them: one, few, many, other. The value `count` chooses.
"""
import re


def plural_form(language, count):
    """Known: Russian, Ukrainian, Belarusian; every other language as English. For one with other forms (Polish, Arabic) add its rule."""
    n = abs(count)
    if language in ("ru", "uk", "be"):
        if n != int(n):
            return "other"
        teen = 11 <= n % 100 <= 14
        if n % 10 == 1 and not teen:
            return "one"
        return "few" if 2 <= n % 10 <= 4 and not teen else "many"
    return "one" if n == 1 else "other"


class Messages:
    def __init__(self, language, texts, fallback="en"):
        self._language = language
        self._texts = texts
        self._fallback = fallback

    def say(self, key, **values):
        text = self._text(self._language, key, values)
        if text is None:
            text = self._text(self._fallback, key, values)
        if text is None:
            return key
        return re.sub(r"\{([^{}]*)\}", lambda m: str(values.get(m[1], m[0])), text)

    def _text(self, language, key, values):
        text = self._texts.get(language, {}).get(key)
        if isinstance(text, dict):
            text = text.get(plural_form(language, values["count"]), text.get("other")) if "count" in values else None
        return text

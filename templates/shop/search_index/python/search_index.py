"""Finds the texts that hold every word of a query, the last word may be unfinished. In memory, no locks."""
import collections
import re


class SearchIndex:
    def __init__(self):
        self._texts = {}  # id -> its words with how often, in the order they were added
        self._places = {}  # word -> ids

    def add(self, id, text):
        """In place of an older text of this id."""
        self.remove(id)
        self._texts[id] = collections.Counter(_words(text))
        for word in self._texts[id]:
            self._places.setdefault(word, set()).add(id)

    def remove(self, id):
        words = self._texts.pop(id, None)
        for word in words or ():
            self._places[word].discard(id)
            if not self._places[word]:
                del self._places[word]
        return words is not None

    def find(self, query):
        """The ids, the best first."""
        words = _words(query)
        if not words:
            return []
        meant = [[word] for word in words[:-1]] + [[w for w in self._places if w.startswith(words[-1])]]
        ids = set.intersection(*(set().union(*(self._places.get(w, ()) for w in one)) for one in meant))
        score = {id: sum(self._texts[id][w] for one in meant for w in one) for id in ids}
        return sorted((id for id in self._texts if id in ids), key=lambda id: -score[id])


def _words(text):
    return re.findall(r"[^\W_]+", text.casefold())

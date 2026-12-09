# SPDX-License-Identifier: GPL-3.0-or-later
"""What an export could not say in the protocol's items, as plain sentences for the user.

Things of one kind are collected under one sentence with the names they concern ("Hair curves of
different lengths are not written: Fur, Beard."), so a scene of many objects gives a short list.
Nothing the items cannot say is dropped without a sentence here.
"""

# How many names a sentence lists before it says how many more there are.
_NAMES_SHOWN = 6


class Report:
    """Sentences in the order their kind was first met, each with the names it concerns."""

    def __init__(self):
        self._kinds = {}        # sentence -> [names], insertion-ordered
        self.left_out = 0       # how many things were left out (for the summary)

    def add(self, sentence, name=None, left_out=True):
        """One thing of a kind: `sentence` says what happened to all of them, `name` which one this is."""
        names = self._kinds.setdefault(sentence, [])
        if name is not None and name not in names:
            names.append(name)
        if left_out:
            self.left_out += 1

    def note(self, sentence):
        """A sentence of its own, with no names (said once)."""
        self.add(sentence, None, left_out=False)

    def sentences(self):
        """The report as a list of sentences."""
        result = []
        for sentence, names in self._kinds.items():
            if not names:
                result.append(sentence)
                continue
            shown = ", ".join(names[:_NAMES_SHOWN])
            more = len(names) - _NAMES_SHOWN
            if more > 0:
                shown += f" and {more} more"
            result.append(f"{sentence}: {shown}.")
        return result

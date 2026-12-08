"""example/check/game.py: what the example game gives floplib's check (its
manifest's GAME_CHECK; check/README.md says each name)."""


class _Check:
    NAME = "example/check/check"
    SUBJECTS = "example/check/subjects"
    BUILD = ("example/check/build",)
    BUILT = "the example's harnesses and data"
    NEEDS_DEFAULT = frozenset({"harness"})
    SCRIPT = "example/check/check"


check = _Check()

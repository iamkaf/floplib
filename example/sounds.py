"""example/sounds.py: SNDS, the example's recordings, from sounds.txt
(--sounds): floplib's maker (../pack/sounds.py) reading the example's own
text, for the Python packer. sounds.c is the same maker for floplib's
packer in C, which the example's build uses."""
import importlib.util
import os

_spec = importlib.util.spec_from_file_location(
    "floplib_sounds", os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "pack", "sounds.py"))
_maker = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(_maker)
pack = _maker.pack

OPTIONS = [("--sounds", "sounds.txt")]
C = ["sounds.c"]

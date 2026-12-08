"""check/site/sitecustomize.py: every Python the tools start on Windows
behaves as on Linux, whether or not it imports check/port.py itself.

port.py puts this directory on PYTHONPATH (it and every step's
environment), so each Python child loads this at its start, which loads
port: text it writes is LF and UTF-8, and a script it runs by its path runs
by its #! line. Nothing on Linux, where nothing puts this directory on
any path. A game whose tools import a port.py of their own keeps a copy of
this beside it."""
import importlib.util
import os
import sys

if os.name == "nt" and "port" not in sys.modules:
    _path = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "port.py")
    _spec = importlib.util.spec_from_file_location("port", _path)
    _port = importlib.util.module_from_spec(_spec)
    sys.modules["port"] = _port     # the tools' own `import port` finds this one
    _spec.loader.exec_module(_port)

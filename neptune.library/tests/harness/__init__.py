"""neptune.library's harness: the suite's own parts, on the class suites' shared harness (neptune_class/clstest),
which this puts on the import path."""
import pathlib
import sys

_FRAMEWORK = str(pathlib.Path(__file__).resolve().parents[3] / 'neptune_class')
if _FRAMEWORK not in sys.path:
    sys.path.insert(0, _FRAMEWORK)

"""The m68k leg: the script runner and the class's pure files built in the toolchain image as a libnix program,
script68k, and run under vamos (the class suites' shared leg, neptune_class/clstest/m68k.py)."""
import pathlib

from clstest import framework
from clstest import m68k as shared

from harness import build

PROGRAM = build.OUT / 'script68k'
MAIN = build.TESTS / 'm68k' / 'main68k.c'
SCRIPTS = build.OUT / 'scripts'
STACK_KIB = 16


def available():
    """Why the leg can't run here, or None when it can."""
    return shared.available()


def program():
    """Build script68k in the container if a source changed, and return its path."""
    sources = build.class_sources() + build.runner_sources() + [MAIN]
    inputs = sources + build.headers() + [pathlib.Path(__file__)]
    includes = [framework.INCLUDE, framework.FRAMEWORK, build.CLASS, build.HOST]
    return shared.build(PROGRAM, sources, includes, [], inputs)


def outputs(scripts):
    """Run each script under vamos, in one run: {name: output lines}, for scripts given as {name: text}."""
    SCRIPTS.mkdir(parents=True, exist_ok=True)
    names = []
    for name, text in scripts.items():
        (SCRIPTS / name).write_text(text)
        names.append(str((SCRIPTS / name).relative_to(build.TESTS)))
    output = shared.run(program(), names, build.TESTS, STACK_KIB)
    found = {}
    for chunk in output.split('=== ')[1:]:
        name, _, text = chunk.partition('\n')
        found[pathlib.Path(name).name] = text.splitlines()
    return found

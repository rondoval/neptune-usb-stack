"""The debug header, include/debug.h, built in the toolchain image as a libnix program and run under vamos (the
suites' shared leg, neptune_class/clstest/m68k.py): what its prints write to the ports of Emu68's log."""
import dataclasses
import pathlib

from clstest import framework, m68k

from harness import build

PROGRAM = build.OUT / 'debugport'
MAIN = build.TESTS / 'm68k' / 'debugport.c'
STACK_KIB = 16


@dataclasses.dataclass
class Printed:
    """What one print wrote: the strings, or the bytes as one text, and the ports that took them."""
    strings: list
    text: str
    ports: set


def unavailable():
    """Why the program can't be built or run here, or None when it can."""
    return m68k.available()


def program():
    """Build the program in the container if a source changed, and return its path."""
    inputs = [MAIN, framework.INCLUDE / 'debug.h', pathlib.Path(__file__)]
    return m68k.build(PROGRAM, [MAIN], [framework.INCLUDE], ['-Wno-unused-function'], inputs)


def prints(diag, ram, *what):
    """Make the prints on a tree and a stack (m68k/debugport.c), and return one Printed for each."""
    output = m68k.run(program(), [diag, ram, *map(str, what)], build.TESTS, STACK_KIB)
    found, strings, ports = [], [], set()
    for line in output.splitlines():
        kind, _, rest = line.partition(' ')
        if kind == 'string':
            port, _, text = rest.partition(' ')
            strings.append(text)
            ports.add(int(port, 16))
            continue
        count, port, text = rest.split(' ', 2)
        assert kind == 'bytes' and int(count) == len(text), line
        found.append(Printed(strings, text, ports | ({int(port, 16)} if text else set())))
        strings, ports = [], set()
    return found

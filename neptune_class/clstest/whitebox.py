"""Whitebox tests of an old class: its own functions, compiled out of the file that runs on the Amiga.

A class written before the class framework keeps its logic in the file that also opens libraries, runs its
task and builds its GUI, and that file never compiles on the host. Each of its functions sits between fold
markers, `/* /// "name()" */` and `/* \\\\\\ */`, so a suite names the folds it tests and this builds them,
unchanged, into a host program with:

- the class file's own #include lines, and its libname when a fold uses it, so the folds see what they see on the Amiga: the
  class's headers, the NDK's, Neptune's force-included aros_compat.h, and neptune.library's prototypes as
  sfdc makes them from neptune.sfd;
- whitebox/include/ first on the include path, standing in for the headers only the Amiga build can take
  (common.h with its inline library calls, MUI), and whitebox_folds.h before the class's own headers, which
  drops the 68k register bindings of an LVO's parameters (dev.h's);
- the host models of Exec and neptune.library (whitebox/*.c, whitebox.h), which keep the rules a class
  must keep and print a "fault" line when it breaks one;
- the suite's runner, which reads a script on stdin, drives the folds through the models, and prints what
  happened, one line per event.

`#line` keeps the class file's own name and line numbers in compiler messages and sanitizer reports. The
folds are compiled with the sanitizers and the class's own warnings, as the Amiga build has them: gcc's
defaults, as errors. The runner and the models take the suite's -Wall -Wextra -Werror. The Amiga build turns
off -Wint-conversion; here it stays on, so a pointer kept in a ULONG fails to build instead of being cut to
32 bits.

The NDK's integer types have the 68k's sizes on the host, but its pointers do not, nor its byte order: a fold
that converts byte order (aros_compat.h's AROS_*2* macros) needs a host override first. A class moves out of
this tier when its logic moves into Pure or Ports files of its own.
"""
import hashlib
import os
import pathlib
import re
import subprocess

from clstest import framework, hostbuild, toolchain

WHITEBOX = framework.FRAMEWORK / 'clstest' / 'whitebox'
SHIMS = WHITEBOX / 'include'
SFD = framework.NEPTUNE / 'neptune.library' / 'neptune.sfd'
AROS_COMPAT = framework.INCLUDE / 'aros_compat.h'

FOLD_START = re.compile(r'^/\* /// "(?P<name>[^"]+)" \*/\s*$')
FOLD_END = re.compile(r'^/\* \\\\\\ \*/\s*$')
LIBNAME = re.compile(r'^static const STRPTR libname = .*;\s*$')


class RunFailure(Exception):
    """The program ended abnormally: a sanitizer report, a crash, or a model that gave up."""


def folds(path):
    """The folds of a class file: title -> (line number of its first line, its text), markers left out."""
    found = {}
    lines = path.read_text(encoding='latin-1').splitlines()
    title = None
    for number, line in enumerate(lines, 1):
        start = FOLD_START.match(line)
        if start:
            title, first, body = start.group('name'), number + 1, []
        elif FOLD_END.match(line) and title:
            found[title] = (first, '\n'.join(body))
            title = None
        elif title:
            body.append(line)
    return found


def preamble(path, bodies):
    """What the folds need from outside them: the file's #include lines before its first fold, and libname
    if one of the fold bodies uses it."""
    lines = path.read_text(encoding='latin-1').splitlines()
    first_fold = next(i for i, line in enumerate(lines) if FOLD_START.match(line))
    includes = [line for line in lines[:first_fold] if line.startswith('#include')]
    if not any(re.search(r'\blibname\b', body) for body in bodies):
        return includes
    return includes + [line for line in lines if LIBNAME.match(line)]


def unit(class_file, names, target):
    """Write the C of the named folds, in the order given, after the file's preamble; return the target."""
    available = folds(class_file)
    missing = [name for name in names if name not in available]
    if missing:
        raise KeyError(f'{class_file.name} has no fold named {", ".join(missing)}')
    bodies = [available[name][1] for name in names]
    text = [f'/* made by clstest.whitebox from {class_file.name}: do not edit */', '#include "whitebox_folds.h"',
            *preamble(class_file, bodies)]
    for name in names:
        first, body = available[name]
        text += [f'#line {first} "{class_file}"', body]
    target.write_text('\n'.join(text) + '\n', encoding='latin-1')
    return target


def sources():
    """The models' C, which every whitebox program links."""
    return sorted(WHITEBOX.glob('*.c'))


def headers():
    """The models' header and the stand-in headers."""
    return sorted(WHITEBOX.glob('*.h')) + sorted(SHIMS.rglob('*.h'))


def include_flags(class_dir, out, extra):
    """The include options: the stand-ins first, then the class, the suite's own, the framework, Neptune and the
    sfdc prototypes, then the NDK's as system headers, with aros_compat.h forced in as the build does."""
    paths = [SHIMS, class_dir, *extra, WHITEBOX, framework.FRAMEWORK, framework.INCLUDE,
             toolchain.sfd_protos(out, SFD, 'neptune')]
    ndk = toolchain.ndk(out, 'WHITEBOX_NDK_INCLUDE')
    return [f'-I{p}' for p in paths] + [f'-isystem{ndk}', '-include', str(AROS_COMPAT)]


def class_program(out, class_file, names, runner_sources, variable):
    """A suite's program, built if needed: the named folds of the class file, or of the copy the environment
    variable names (an older one, to see a test fail on it, with the class's headers as they were beside it).
    Each copy gets a folder of its own under @out, which also keeps the NDK headers and sfdc's prototypes."""
    named = os.environ.get(variable)
    source = pathlib.Path(named).resolve() if named else class_file
    folder = out / 'whitebox'
    if named:
        folder = out / f'whitebox-{hashlib.sha1(str(source).encode()).hexdigest()[:8]}'
    folder.mkdir(parents=True, exist_ok=True)
    return program(folder / 'runner', source, names, runner_sources, out)


def program(target, class_file, names, runner_sources, out):
    """Build the folds with the runner and the models into a host program, if anything changed; return it.

    The folds' C and object go beside the target; the NDK headers and sfdc's prototypes into @out. The
    class's name for CLASS_NAME is its folder's, as add_neptune_class() gives it."""
    out.mkdir(parents=True, exist_ok=True)
    target.parent.mkdir(parents=True, exist_ok=True)
    generated = target.parent / f'{class_file.stem.split(".")[0]}_folds.c'
    runner_dirs = sorted({path.parent for path in runner_sources})
    inputs = [class_file, *runner_sources, *sources(), *headers(), *class_file.parent.glob('*.h'),
              pathlib.Path(__file__)]
    if hostbuild.fresh(target, inputs):
        return target
    unit(class_file, names, generated)
    includes = include_flags(class_file.parent, out, runner_dirs)
    includes.append(f'-DCLASS_NAME="{class_file.parent.name}.usbclass"')
    folds_object = hostbuild.compile_files(generated.with_suffix('.o'), [generated],
                                           [*class_flags(), *includes, '-c'], out, 'whitebox folds')
    options = hostbuild.flags(shared=False) + includes
    return hostbuild.compile_files(target, [folds_object, *runner_sources, *sources()], options, out, 'whitebox')


def class_flags():
    """The folds' flags: the suite's, with the class's own warnings in place of the suite's (gcc's defaults, as
    the Amiga build has them), as errors."""
    return [flag for flag in hostbuild.flags(shared=False) if flag not in hostbuild.WARNINGS] + ['-Werror']


def run(executable, script, timeout=10):
    """Run a script through the program; its output lines. An abnormal end raises with what it printed.

    A run takes milliseconds: one that takes @timeout seconds loops without waiting, and is killed. The models
    end one that prints without end, and AddressSanitizer one that grows past 1 GiB. Leaks are not checked: a
    reboot does not come back to free what the fold allocated, and Exec's memory is the models' to keep."""
    env = dict(os.environ)
    env.setdefault('ASAN_OPTIONS', 'detect_leaks=0:hard_rss_limit_mb=1024')
    env.setdefault('UBSAN_OPTIONS', 'print_stacktrace=1')
    try:
        result = subprocess.run([str(executable)], input=script, capture_output=True, text=True, timeout=timeout,
                                env=env)
    except subprocess.TimeoutExpired as expired:
        raise RunFailure(f'no end after {timeout} s: a fold loops without waiting') from expired
    lines = result.stdout.splitlines()
    if result.returncode:
        raise RunFailure(f'exit {result.returncode}\n' + '\n'.join(lines[-40:]) + '\n' + result.stderr[-6000:])
    return lines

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

neptune.library's own folds build the same way (library_program()), for a suite of the library's: its #include
lines and the library's headers, behind whitebox/library/wbl_folds.h, which gives the host what the library's
build settings give the Amiga. So do another library's, neptune.vhi's, with all of its file before the first
fold. Its calls of its own functions take the library base, as its definitions do:
whitebox/library/ stands in for the inline headers and the class calls, and library_inline() makes the inline
calls from neptune.sfd. Such a program links the Exec model and the world, but not the model of the library:
the runner plays the rest of the library itself, and the classes.
"""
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

LIBRARY = framework.NEPTUNE / 'neptune.library'
LIBRARY_FILE = LIBRARY / 'neptune.library.c'
LIBRARY_SHIMS = WHITEBOX / 'library'
# an SFD function line: return type, name, parameters, registers
SFD_FUNCTION = re.compile(r'^(?P<ret>.*?)\b(?P<name>\w+)\s*\((?P<params>[^()]*)\)\s*\([^()]*\)\s*$')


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


def preamble(path, bodies, whole=False):
    """What the folds need from outside them: the file's #include lines before its first fold, or with @whole
    all of its lines there, and libname if one of the fold bodies uses it."""
    lines = path.read_text(encoding='latin-1').splitlines()
    first_fold = next(i for i, line in enumerate(lines) if FOLD_START.match(line))
    includes = [line for line in lines[:first_fold] if whole or line.startswith('#include')]
    if not any(re.search(r'\blibname\b', body) for body in bodies):
        return includes
    return includes + [line for line in lines if LIBNAME.match(line)]


def unit(class_file, names, target, head='whitebox_folds.h', prelude=None, whole_preamble=False, external=()):
    """Write the C of the named folds, in the order given, after @head, the file's preamble (preamble()) and the
    suite's @prelude header, if any; return the target. The folds named in @external lose the static of their
    definitions, so the runner can call them: a definition starts its line, a function's static variables do not."""
    available = folds(class_file)
    missing = [name for name in names if name not in available]
    if missing:
        raise KeyError(f'{class_file.name} has no fold named {", ".join(missing)}')
    bodies = [available[name][1] for name in names]
    text = [f'/* made by clstest.whitebox from {class_file.name}: do not edit */', f'#include "{head}"',
            *preamble(class_file, bodies, whole_preamble)]
    if prelude:
        text.append(f'#include "{prelude}"')
    for name in names:
        first, body = available[name]
        if name in external:
            body = re.sub(r'^static\s+', '', body, flags=re.MULTILINE)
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


def class_program(out, class_file, names, runner_sources, prelude=None):
    """A suite's program, built if needed, from the named folds of the class file into out/whitebox; @out also
    keeps the NDK headers and sfdc's prototypes. @prelude, a header in the runner's folder, follows the class
    file's own #include lines. The class as it was at a commit is the suite's run.sh rev."""
    return program(out / 'whitebox' / 'runner', class_file, names, runner_sources, out, prelude)


def program(target, class_file, names, runner_sources, out, prelude=None, external=(), include_dirs=(),
            fold_flags=()):
    """Build the folds with the runner and the models into a host program, if anything changed; return it.

    The folds' C and object go beside the target; the NDK headers and sfdc's prototypes into @out. The
    class's name for CLASS_NAME is its folder's, as add_neptune_class() gives it. @prelude, if given, is
    included after the class file's #include lines; the folds in @external can be called from the runner
    (unit()). @include_dirs are searched after the runner's folders, for headers the class's build finds
    outside its folder; @fold_flags go to the folds' compiler after the others."""
    out.mkdir(parents=True, exist_ok=True)
    target.parent.mkdir(parents=True, exist_ok=True)
    generated = target.parent / f'{class_file.stem.split(".")[0]}_folds.c'
    runner_dirs = sorted({path.parent for path in runner_sources})
    found = [*runner_dirs, *map(pathlib.Path, include_dirs)]
    inputs = [class_file, *runner_sources, *sources(), *headers(), *class_file.parent.glob('*.h'),
              *[header for folder in found for header in folder.glob('*.h')], pathlib.Path(__file__)]
    if hostbuild.fresh(target, inputs):
        return target
    unit(class_file, names, generated, prelude=prelude, external=external)
    includes = include_flags(class_file.parent, out, [*runner_dirs, *include_dirs])
    includes.append(f'-DCLASS_NAME="{class_file.parent.name}.usbclass"')
    folds_object = hostbuild.compile_files(generated.with_suffix('.o'), [generated],
                                           [*class_flags(), *includes, *fold_flags, '-c'], out, 'whitebox folds')
    options = hostbuild.flags(shared=False) + includes
    return hostbuild.compile_files(target, [folds_object, *runner_sources, *sources()], options, out, 'whitebox')


def class_flags():
    """The folds' flags: the suite's, with the class's own warnings in place of the suite's (gcc's defaults, as
    the Amiga build has them), as errors."""
    return [flag for flag in hostbuild.flags(shared=False) if flag not in hostbuild.WARNINGS] + ['-Werror']


def library_inline(out):
    """neptune.library's calls of its own functions, for its folds: out/library-include/inline/neptune.h, made
    from neptune.sfd when the SFD or this file is newer. Its folder is returned.

    Each function takes the library base last, the one the calling fold has in scope (NEPTUNE_BASE_NAME,
    neptune.library.h's `ps`), as the library's own definitions do; a varargs one takes it first, so a
    runner can define it. A fold that defines one sets WBL_FOLD_<name>, which leaves out its prototype: the
    SFD's parameter types (APTR) are not the definition's."""
    folder = out / 'library-include'
    target = folder / 'inline' / 'neptune.h'
    newest = max(SFD.stat().st_mtime, pathlib.Path(__file__).stat().st_mtime)
    if target.exists() and target.stat().st_mtime >= newest:
        return folder
    text = ['/* made by clstest.whitebox from neptune.sfd: do not edit */', '#ifndef CLSTEST_WBL_INLINE_NEPTUNE_H',
            '#define CLSTEST_WBL_INLINE_NEPTUNE_H', '#include <libraries/neptune.h>', 'struct PsdBase;']
    varargs = False
    for line in (raw.strip() for raw in SFD.read_text(encoding='latin-1').splitlines()):
        if line == '==varargs':
            varargs = True
        elif line and not line.startswith(('==', '*')):
            text += inline_call(line, varargs)
            varargs = False
    target.parent.mkdir(parents=True, exist_ok=True)
    target.write_text('\n'.join(text + ['#endif']) + '\n', encoding='latin-1')
    return folder


def inline_call(line, varargs):
    """The prototype and call macro of one SFD function line, for library_inline()."""
    match = SFD_FUNCTION.match(line)
    if not match:
        raise ValueError(f'neptune.sfd: cannot read {line!r}')
    ret, name = match['ret'].strip(), match['name']
    params = [param.strip() for param in match['params'].split(',') if param.strip()]
    if varargs:
        prototype = f'{ret} ({name})(struct PsdBase *ps, {", ".join(params)});'
        call = f'#define {name}(...) ({name})(NEPTUNE_BASE_NAME, __VA_ARGS__)'
    else:
        names = [f'_a{index}' for index in range(len(params))]
        prototype = f'{ret} ({name})({", ".join(params + ["struct PsdBase *ps"])});'
        call = f'#define {name}({", ".join(names)}) ({name})({", ".join(names + ["NEPTUNE_BASE_NAME"])})'
    return [f'#ifndef WBL_FOLD_{name}', prototype, '#endif', call]


def library_models():
    """The models a library suite links: Exec and the world, not the library's."""
    return [WHITEBOX / 'wb_exec.c', WHITEBOX / 'wb_world.c']


def library_program(out, names, runner_sources, prelude, source=LIBRARY_FILE, fold_flags=()):
    """A library suite's program, built if needed, from the named folds of neptune.library.c into
    out/whitebox, with the runner and library_models(); @out also keeps the NDK headers, sfdc's prototypes and
    library_inline()'s calls. A fold that defines one of the library's functions comes before the folds that
    call it. @prelude, a header of the runner's, follows the library's own #include lines: what the folds call
    that the runner plays and no header declares, such as the file's static functions.

    @source names another of Neptune's libraries, one that keeps all its folds need in front of its first fold
    (neptune.vhi.c): of that the whole preamble is taken, and its folder is on the include path. @fold_flags
    go to the folds' compiler after the others."""
    target = out / 'whitebox' / 'runner'
    out.mkdir(parents=True, exist_ok=True)
    target.parent.mkdir(parents=True, exist_ok=True)
    generated = target.parent / f'{source.stem.replace(".", "_")}_folds.c'
    runner_dirs = sorted({path.parent for path in runner_sources})
    inputs = [source, SFD, *runner_sources, *library_models(), *headers(), *LIBRARY_SHIMS.rglob('*.h'),
              *source.parent.glob('*.h'), pathlib.Path(__file__)]
    if hostbuild.fresh(target, inputs):
        return target
    unit(source, names, generated, head='wbl_folds.h', prelude=prelude, whole_preamble=source != LIBRARY_FILE)
    paths = [LIBRARY_SHIMS, library_inline(out), source.parent, *runner_dirs, WHITEBOX, SHIMS, framework.INCLUDE,
             framework.FRAMEWORK, toolchain.sfd_protos(out, SFD, 'neptune')]
    ndk = toolchain.ndk(out, 'WHITEBOX_NDK_INCLUDE')
    includes = [f'-I{p}' for p in paths] + [f'-isystem{ndk}', '-include', str(AROS_COMPAT)]
    defined = [f'-DWBL_FOLD_{name[:-2]}' for name in names if name.endswith('()')]
    folds_object = hostbuild.compile_files(generated.with_suffix('.o'), [generated],
                                           [*class_flags(), *includes, *defined, *fold_flags, '-c'], out,
                                           'whitebox folds')
    options = hostbuild.flags(shared=False) + includes
    return hostbuild.compile_files(target, [folds_object, *runner_sources, *library_models()], options, out,
                                   'whitebox')


def run(executable, script, timeout=10, leaks=False):
    """Run a script through the program; its output lines. An abnormal end raises with what it printed.

    A run takes milliseconds: one that takes @timeout seconds loops without waiting, and is killed. The models
    end one that prints without end, and AddressSanitizer one that grows past 1 GiB. Leaks are checked only
    with @leaks: for a class's folds, a reboot does not come back to free what the fold allocated, and Exec's
    memory is the models' to keep; a library suite's runner frees all it made."""
    env = dict(os.environ)
    env.setdefault('ASAN_OPTIONS', f'detect_leaks={int(leaks)}:hard_rss_limit_mb=1024')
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

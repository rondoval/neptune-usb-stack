"""Building class files on the host: a shared library for Python, or a program.

The flags are the host suite's (gnu23, -Wall -Wextra -Werror, AddressSanitizer and UndefinedBehaviorSanitizer);
a coverage build leaves the sanitizers out, whose checks are branches of their own. A build is redone only when
an input is newer than its output.
"""
import os
import re
import subprocess
import sys

BASE = ['-std=gnu23', '-O1', '-g', '-fno-omit-frame-pointer']
SANITIZERS = ['-fsanitize=address,undefined', '-fno-sanitize-recover=undefined']
WARNINGS = ['-Wall', '-Wextra', '-Werror']
SHARED = ['-fPIC', '-shared']


def flags(shared=True, coverage=False):
    """The compiler's flags: for a shared library or a program, with the sanitizers or for coverage."""
    chosen = BASE + (SHARED if shared else [])
    chosen += ['--coverage'] if coverage else SANITIZERS
    return chosen + WARNINGS


def fresh(target, inputs):
    """Whether the target exists and no input is newer."""
    return target.exists() and all(p.stat().st_mtime <= target.stat().st_mtime for p in inputs)


def compile_files(target, sources, options, cwd, what):
    """Run gcc over the sources into the target with the options; a failure raises with gcc's complaint."""
    command = ['gcc', *options, '-o', str(target), *map(str, sources)]
    result = subprocess.run(command, cwd=cwd, capture_output=True, text=True)
    if result.returncode:
        raise RuntimeError(f'{what} build failed:\n' + result.stderr)
    return target


def asan_runtime():
    """The AddressSanitizer runtime a sanitized library needs preloaded into Python."""
    return subprocess.run(['gcc', '-print-file-name=libasan.so'], capture_output=True, text=True,
                          check=True).stdout.strip()


def preload_asan(config, marker):
    """Run pytest again with the ASan runtime first in the process, unless the marker variable says it is.

    Called from a suite's pytest_configure(). Python itself leaks by design, so leak checks are off: a
    library's leaks are its own tests' to check.
    """
    if os.environ.get(marker):
        return
    # the new process inherits the file descriptors: give back the terminal first
    capture = config.pluginmanager.getplugin('capturemanager')
    if capture:
        capture.stop_global_capturing()
    env = dict(os.environ)
    env['LD_PRELOAD'] = asan_runtime()
    env[marker] = '1'
    env.setdefault('ASAN_OPTIONS', 'detect_leaks=0:abort_on_error=1')
    env.setdefault('UBSAN_OPTIONS', 'print_stacktrace=1:halt_on_error=1')
    os.execve(sys.executable, [sys.executable, '-m', 'pytest', *sys.argv[1:]], env)


def file_kind(path):
    """A file's kind as its header says, by the first word of a line of its first comment: 'Pure' (no Exec, no
    Neptune: held to the pure files' coverage gates) or 'Ports' (calls the system through ports, with host
    stand-ins), or None when it says neither."""
    match = re.search(r'^ \* (Pure|Ports)\b', path.read_text(encoding='latin-1').split('*/')[0], re.M)
    return match.group(1) if match else None

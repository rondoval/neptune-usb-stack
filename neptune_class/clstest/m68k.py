"""The m68k leg: a suite's entry points built in the toolchain image as a libnix program, run under vamos.

The same C the host build tests runs on a 68k with the 68k's sizes, byte order and alignment.
"""
import pathlib
import shutil
import subprocess

from clstest import framework, toolchain

FLAGS = ['-std=gnu23', '-O2', '-m68020', '-mcrt=nix20', '-Wall', '-Wextra', '-Werror']


def available():
    """Why the leg can't run here, or None when it can."""
    if not shutil.which('docker'):
        return 'docker is not installed'
    if not shutil.which('vamos'):
        return 'vamos is not installed'
    image = toolchain.image()
    images = subprocess.run(['docker', 'images', '-q', image], capture_output=True, text=True)
    return None if images.stdout.strip() else f'the image {image} is not pulled'


def inside(path):
    """A path under Neptune's root as the container sees it."""
    return '/work/' + str(pathlib.Path(path).relative_to(framework.NEPTUNE))


def build(program, sources, includes, options, inputs):
    """Build the program in the container from the sources, with the include folders and the options added to
    FLAGS, unless no input is newer; return its path."""
    if program.exists() and all(p.stat().st_mtime <= program.stat().st_mtime for p in inputs):
        return program
    program.parent.mkdir(parents=True, exist_ok=True)
    command = ['docker', 'run', '--rm', '-v', f'{framework.NEPTUNE}:/work', '-w', '/work',
               '-u', toolchain.docker_uid(), '-e', 'HOME=/tmp', toolchain.image(), 'm68k-amigaos-gcc', *FLAGS,
               *options, *[f'-I{inside(folder)}' for folder in includes], '-o', inside(program),
               *[inside(source) for source in sources]]
    result = subprocess.run(command, capture_output=True, text=True)
    if result.returncode:
        raise RuntimeError('m68k build failed:\n' + result.stdout + result.stderr)
    return program


def run(program, arguments, cwd, stack_kib, timeout=600):
    """Run the program under vamos in cwd (vamos maps the current drawer, not absolute host paths: the program
    and its files are named relative to it); its output, or a raise when it fails."""
    command = ['vamos', '-q', '-C', '68020', '-s', str(stack_kib), str(pathlib.Path(program).relative_to(cwd)),
               *arguments]
    result = subprocess.run(command, capture_output=True, text=True, timeout=timeout, cwd=cwd)
    if result.returncode:
        raise RuntimeError(f'{pathlib.Path(program).name} failed:\n' + result.stdout + result.stderr)
    return result.stdout

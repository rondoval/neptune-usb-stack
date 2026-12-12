"""The toolchain image, and the system headers a host build takes from it.

The image tag is the one scripts/docker-build.sh builds Neptune with: it owns the tag, and the suites read it
from there. The AmigaOS types come from the NDK 3.2's own headers, as on the Amiga: with C99 their
exec/types.h gives the 68k's sizes. They are copied once out of the image into a suite's build folder
(an environment variable can name another copy); delete that folder to take them again.
"""
import os
import pathlib
import re
import shutil
import subprocess

from clstest import framework

IMAGE_NDK = '/opt/amiga/m68k-amigaos/ndk-include'
IMAGE_SDK = '/opt/amiga/m68k-amigaos/include'


def image():
    """The toolchain image's tag, as scripts/docker-build.sh names it."""
    script = (framework.NEPTUNE / 'scripts' / 'docker-build.sh').read_text()
    return re.search(r'IMAGE=\$\{NEPTUNE_BUILD_IMAGE:-"([^"]+)"\}', script).group(1)


def docker_uid():
    """The -u option that keeps a container's outputs owned by the user."""
    return f'{os.getuid()}:{os.getgid()}'


def from_image(target, copies, variable):
    """Copy headers out of the toolchain image into the target folder, each (path in the image, path under the
    folder) pair of the copies; a copy cut short leaves only a .partial folder, which the next run replaces. The
    variable, which names another copy, goes into the complaint without docker."""
    if not shutil.which('docker'):
        raise RuntimeError(f'the host build needs {target.name}: set {variable}, or docker and {image()}')
    partial = target.with_name(target.name + '.partial')
    shutil.rmtree(partial, ignore_errors=True)
    partial.mkdir(parents=True)
    container = subprocess.run(['docker', 'create', image()], capture_output=True, text=True,
                               check=True).stdout.strip()
    try:
        for source, local in copies:
            destination = partial / local
            destination.parent.mkdir(parents=True, exist_ok=True)
            subprocess.run(['docker', 'cp', '-q', f'{container}:{source}', str(destination)], check=True)
    finally:
        subprocess.run(['docker', 'rm', '-f', container], capture_output=True)
    partial.rename(target)
    return target


def system_headers(target, variable, copies):
    """A folder of system headers: the one the variable names, else the copy taken from the image."""
    if os.environ.get(variable):
        return pathlib.Path(os.environ[variable])
    return target if target.exists() else from_image(target, copies, variable)


def ndk(out, variable):
    """The NDK's C headers: the variable's folder, else a copy taken once into out/ndk-include."""
    return system_headers(out / 'ndk-include', variable, [(f'{IMAGE_NDK}/.', '.')])

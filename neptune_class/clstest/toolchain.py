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
    """The toolchain image's tag, as scripts/docker-build.sh takes it: NEPTUNE_BUILD_IMAGE, else its default."""
    if os.environ.get('NEPTUNE_BUILD_IMAGE'):
        return os.environ['NEPTUNE_BUILD_IMAGE']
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


def sfd_protos(out, sfd, basename):
    """A library's C prototypes, made from its SFD by the image's sfdc as the build makes them, into
    out/sfd-include/clib/<basename>_protos.h; made again when the SFD is newer. The folder is returned."""
    folder = out / 'sfd-include'
    target = folder / 'clib' / f'{basename}_protos.h'
    if target.exists() and target.stat().st_mtime >= sfd.stat().st_mtime:
        return folder
    if not shutil.which('docker'):
        raise RuntimeError(f'the host build needs {target.name}: docker and {image()}')
    command = ['docker', 'run', '--rm', '-i', image(), 'sh', '-c',
               'cat > /tmp/lib.sfd && sfdc --addvectors none --target m68k-amigaos --mode clib /tmp/lib.sfd']
    made = subprocess.run(command, input=sfd.read_bytes(), capture_output=True, check=True).stdout
    target.parent.mkdir(parents=True, exist_ok=True)
    target.write_bytes(made)
    return folder

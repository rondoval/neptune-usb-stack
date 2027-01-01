"""Build the suite's programs, as host programs:

- the policy's runner: tests/host/runner.c with the over-current policy of classes/hub_overcurrent.h, the
  header hub.usbclass and hubss.usbclass share. The header's policy is plain C and its timer part is left out
  (NHOC_POLICY_ONLY);
- the port runner of each class: tests/host/ports/ports.c with the folds of the class file that read and
  acknowledge what changed at a port, by clstest.whitebox, and the shared host models. The folds take the
  policy header without its timer part, too: they do not use it;
- the link runner: tests/host/link/link.c with the folds of hubss.class.c that recover a port whose SuperSpeed
  link failed, built the same way.

The compiler's flags, the NDK headers and the toolchain image are the shared harness's
(neptune_class/clstest): the NDK headers are copied once out of the image (HUB_NDK_INCLUDE names another copy
for the policy's runner, WHITEBOX_NDK_INCLUDE for the port runners); delete tests/.build/ndk-include to take
them again.
"""
import pathlib

from clstest import hostbuild, toolchain, whitebox

TESTS = pathlib.Path(__file__).resolve().parent.parent
CLASS = TESTS.parent
CLASSES = CLASS.parent
HOST = TESTS / 'host'
OUT = TESTS / '.build'
HEADER = CLASSES / 'hub_overcurrent.h'
PORTS = HOST / 'ports'
PORTS_PRELUDE = 'ports_prelude.h'

# the port runner's folds, definitions before their callers; a revision before the reads that log their
# failures once has no nNotePortRead()
PORT_FOLDS = ['nReadPortStatus()', 'nClearPortStatus()', 'nNotePortRead()', 'nTakePortChange()']
# what the runner calls: static in the class file
PORT_ENTRY = ['nTakePortChange()']
# the classes the port runner is built for: the folder and file of each
PORT_CLASSES = ['hub', 'hubss']

LINK = HOST / 'link'
LINK_PRELUDE = 'link_prelude.h'
# the link runner's folds, and those of them it calls that are static in the class file
LINK_FOLDS = PORT_FOLDS + ['nWarmResetPort()', 'nConfigurePort()', 'nRecoverLink()', 'nFollowLink()']
LINK_ENTRY = ['nTakePortChange()', 'nFollowLink()']


def runner_sources():
    """The runner's C."""
    return sorted(HOST.glob('*.c'))


def program():
    """Build the runner if anything changed, and return its path."""
    OUT.mkdir(exist_ok=True)
    target = OUT / 'policy'
    sources = runner_sources()
    if hostbuild.fresh(target, sources + [HEADER, pathlib.Path(__file__)]):
        return target
    ndk = toolchain.ndk(OUT, 'HUB_NDK_INCLUDE')
    options = hostbuild.flags(shared=False) + [f'-I{CLASSES}', f'-isystem{ndk}']
    return hostbuild.compile_files(target, sources, options, OUT, 'policy runner')


def ports_program(name):
    """Build the port runner of a class of PORT_CLASSES if anything changed, and return its path."""
    class_file = CLASSES / name / f'{name}.class.c'
    available = whitebox.folds(class_file)
    names = [fold for fold in PORT_FOLDS if fold in available]
    return whitebox.program(OUT / f'ports-{name}' / 'runner', class_file, names, [PORTS / 'ports.c'], OUT,
                            PORTS_PRELUDE, external=PORT_ENTRY, include_dirs=[PORTS / name, CLASSES],
                            fold_flags=['-DNHOC_POLICY_ONLY'])


def link_program():
    """Build the link runner if anything changed, and return its path."""
    return whitebox.program(OUT / 'link' / 'runner', CLASSES / 'hubss' / 'hubss.class.c', LINK_FOLDS,
                            [LINK / 'link.c'], OUT, LINK_PRELUDE, external=LINK_ENTRY, include_dirs=[PORTS, CLASSES],
                            fold_flags=['-DNHOC_POLICY_ONLY'])

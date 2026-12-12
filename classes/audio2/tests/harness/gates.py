"""The code gates (test-strategy §11): complexity, duplication and kernel-doc over the class's C, by the class
suites' shared gates (neptune_class/clstest/gates.py), and the class's own rules.

- Cyclomatic complexity at most 10 per function; at most 15 for a function in complexity-allow.txt,
  which gives the reason.
- No duplicated block, as lizard's duplicate detector reports them.
- A kernel-doc comment before every function: "name() - what it does", an "@param:" line for each
  parameter, and "Return:" unless it returns void.
- Includes go down the class's layers (design §2).
- A name in the log for every error the class defines.
- Every host file's header says whether it is pure or ports, which the coverage gates go by.

The gates cover the class's files, the blocks of the class framework it compiles in, and the suite's own C.
"""
import re

from clstest import framework
from clstest import gates as shared

from harness import build

TESTS = build.TESTS
CLASS = build.CLASS
ALLOW_LIST = TESTS / 'complexity-allow.txt'


def sources():
    """Every C file the gates cover: the class's, its blocks', the host suite's and the hardware suite's rig."""
    files = build.class_files('*.c') + build.class_files('*.h')
    files += framework.block_sources(CLASS) + framework.block_headers()
    files += list((TESTS / 'host').rglob('*.[ch]'))
    files += list((TESTS / 'fuzz').glob('*.c')) + list((TESTS / 'm68k').glob('*.c'))
    files += list((TESTS / 'rig').glob('*.[ch]'))
    return sorted(files)


GATES = shared.CodeGates(sources, ALLOW_LIST)


def complexity_findings():
    """Functions over their complexity limit."""
    return GATES.complexity_findings()


def duplicate_findings():
    """Duplicated blocks of code lizard reports, one finding per block."""
    return GATES.duplicate_findings()


def kerneldoc_findings():
    """Functions whose comment is missing or doesn't follow kernel-doc."""
    return GATES.kerneldoc_findings()


# The subsystems, lowest first (design §2, "Direction"): a file includes headers of its own folder and of
# folders below its own, never above. The lowest, common/, is the class framework's (neptune_class/common/). The glue, at the class's top level and in glue/, may include any of them.
LAYERS = ['common', 'model', 'ports', 'quirks', 'settings', 'front', 'codec', 'engine', 'clock', 'control', 'stream',
          'portmap', 'diag', 'binding', 'ahi', 'gui', 'glue']
GLUE_HEADER = 'usbaudio2.h'
GLUE_CLIENTS = {'', 'glue', 'gui'}    # only the glue and the GUI include the glue's header
NEPTUNE_SHARED = {'common.h', 'class_version.h', 'mui_base.h', 'debug.h'}   # the framework's, for the glue and GUI


def include_findings():
    """Class includes that are not written from the class's root, or that go up the layers."""
    findings = []
    for path in build.class_files('*.[ch]'):
        folder = path.parent.name if path.parent != CLASS else ''
        for number, line in enumerate(path.read_text(encoding='latin-1').splitlines(), 1):
            match = re.match(r'\s*#\s*include\s+"([^"]+)"', line)
            if not match:
                continue
            where = f'{path.relative_to(CLASS)}:{number}'
            target = match.group(1)
            target_folder = target.split('/')[0] if '/' in target else None
            if target == GLUE_HEADER or target in NEPTUNE_SHARED:
                findings += [] if folder in GLUE_CLIENTS else [f'{where}: only the glue and the GUI include {target}']
            elif target_folder not in LAYERS:
                findings.append(f'{where}: "{target}" is not written as <subsystem>/<header>')
            elif folder in LAYERS and LAYERS.index(target_folder) > LAYERS.index(folder):
                findings.append(f'{where}: {folder}/ includes {target}, a layer above it')
    for folder in {p.parent.name for p in build.class_files('*.[ch]') if p.parent != CLASS}:
        findings += [] if folder in LAYERS else [f'{folder}/ is no subsystem of the layer list']
    return findings


# A version's wire layouts stay behind its seams (arch rule 2): its parser, its codec, and the one place that
# knows the protocol codes, the binding's version table, which the glue asks (uacBindingServes())
SEAM_CLIENTS = {'binding/uac_bind.c'}


def seam_findings():
    """Class files that include a version's wire header (model/uac_wire<NN>.h) without being that version's
    parser or codec, or the version table."""
    findings = []
    for path in build.class_files('*.[ch]'):
        name = str(path.relative_to(CLASS))
        for version in re.findall(r'#\s*include\s+"model/uac_wire(\d+)\.h"', path.read_text(encoding='latin-1')):
            own = re.fullmatch(rf'(front/uac_parse|codec/uac_codec){version}\w*\.[ch]', name)
            if not own and name not in SEAM_CLIENTS:
                findings.append(f'{name}: includes the {version[0]}.{version[1]} wire layouts outside its seams')
    return findings


def kind_findings():
    """The host files whose header doesn't say whether they are pure or ports (design §2, "Host"): the
    coverage gates go by it."""
    return shared.kind_findings(build.class_sources())


def error_name_findings():
    """The errors of model/uac_error.h without their row in binding/uac_bind.c's ErrorNames."""
    errors = re.findall(r'^\s*(UACERR_\w+)\s*(?:=\s*-?\d+)?\s*,?\s*(?:/\*|$)',
                        (CLASS / 'model' / 'uac_error.h').read_text(encoding='latin-1'), re.M)
    source = (CLASS / 'binding' / 'uac_bind.c').read_text(encoding='latin-1')
    table = re.search(r'ErrorNames\[\] =\s*\{(.*?)\};', source, re.S).group(1)
    named = set(re.findall(r'\[-?(UACERR_\w+)\] =', table))
    return [f'{error} has no name in ErrorNames' for error in errors if error not in named]

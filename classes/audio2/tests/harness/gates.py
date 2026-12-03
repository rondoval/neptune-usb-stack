"""The code gates (test-strategy §11): complexity, duplication and kernel-doc over the class's C.

- Cyclomatic complexity at most 10 per function; at most 15 for a function in complexity-allow.txt,
  which gives the reason.
- No duplicated block, as lizard's duplicate detector reports them.
- A kernel-doc comment before every function: "name() - what it does", an "@param:" line for each
  parameter, and "Return:" unless it returns void.
- A name in the log for every error the class defines.
- Every host file's header says whether it is pure or ports, which the coverage gates go by.
"""
import pathlib
import re
import subprocess
import sys
import tempfile

import lizard

from harness import build

TESTS = pathlib.Path(__file__).resolve().parent.parent
CLASS = TESTS.parent
COMPLEXITY_LIMIT = 10
COMPLEXITY_ALLOWED = 15
ALLOW_LIST = TESTS / 'complexity-allow.txt'


def sources():
    """Every C file the gates cover: the class's, the host suite's and the hardware suite's rig."""
    files = build.class_files('*.c') + build.class_files('*.h')
    files += list((TESTS / 'host').rglob('*.[ch]'))
    files += list((TESTS / 'fuzz').glob('*.c')) + list((TESTS / 'm68k').glob('*.c'))
    files += list((TESTS / 'rig').glob('*.[ch]'))
    return sorted(files)


def functions():
    """(file, lizard function) for every function in the gates' sources."""
    for path in sources():
        for function in lizard.analyze_file(str(path)).function_list:
            yield path, function


def allowed():
    """Function name -> reason, from the allow list."""
    if not ALLOW_LIST.exists():
        return {}
    entries = {}
    for line in ALLOW_LIST.read_text().splitlines():
        if line.strip() and not line.startswith('#'):
            name, _, reason = line.partition(' ')
            entries[name] = reason.strip()
    return entries


def complexity_findings():
    """Functions over their complexity limit."""
    allow = allowed()
    findings = []
    for path, function in functions():
        limit = COMPLEXITY_ALLOWED if function.name in allow else COMPLEXITY_LIMIT
        if function.cyclomatic_complexity > limit:
            findings.append(f'{path.relative_to(CLASS)}:{function.start_line} {function.name}: '
                            f'complexity {function.cyclomatic_complexity} > {limit}')
    return findings


def without_initializers(text):
    """The source with the bodies of brace initializers blanked, lines kept: rows of a const table are
    data, and look alike to a token-based duplicate finder."""
    lines = text.splitlines()
    depth = 0
    pending = False
    for index, line in enumerate(lines):
        braces = line.count('{') - line.count('}')
        if depth > 0 or (pending and line.strip().startswith('{')):
            depth += braces
            lines[index] = ''
            pending = False
            continue
        pending = re.search(r'=\s*$', line) is not None
        if re.search(r'=\s*\{', line) and braces > 0:
            depth = braces
    return '\n'.join(lines) + '\n'


def duplicate_findings():
    """Duplicated blocks of code lizard reports, one finding per block."""
    with tempfile.TemporaryDirectory() as scratch:
        copies = []
        for path in sources():
            copy = pathlib.Path(scratch) / path.relative_to(CLASS)
            copy.parent.mkdir(parents=True, exist_ok=True)
            copy.write_text(without_initializers(path.read_text(encoding='latin-1')), encoding='latin-1')
            copies.append(str(copy))
        command = [sys.executable, '-m', 'lizard', '-Eduplicate', *copies]
        output = subprocess.run(command, capture_output=True, text=True).stdout
        report = output.split('Duplicates', 1)[-1].replace(scratch + '/', '')
    blocks = re.findall(r'Duplicate block:\n-+\n(.*?)\^', report, re.S)
    return [', '.join(line.strip() for line in block.strip().splitlines()) for block in blocks]


def _comment_before(lines, start):
    """The comment block that ends right above line @start (1-based), or ''."""
    index = start - 2
    while index >= 0 and not lines[index].strip():
        index -= 1
    if index < 0 or not lines[index].rstrip().endswith('*/'):
        return ''
    end = index
    while index >= 0 and '/*' not in lines[index]:
        index -= 1
    return '\n'.join(lines[index:end + 1]) if index >= 0 else ''


def _returns_void(lines, function):
    """Whether the function's declaration says it returns void."""
    head = ' '.join(lines[function.start_line - 1:function.start_line + 1])
    before = head.split(function.name.split('::')[-1] + '(', 1)[0]
    return re.search(r'\bvoid\s*$', before) is not None


def _parameter_names(lines, function):
    """A function's parameter names from its source: lizard takes the register binding of an LVO's or a
    hook entry's parameter (`ULONG type asm("d0")`, `struct Hook *hook UAC_REG(a0)`) for its name."""
    text = ' '.join(lines[function.start_line - 1:function.start_line + 5])
    inside = text[text.index('(') + 1:]
    depth, parameters, current = 0, [], ''
    for character in inside:
        if character == ')' and depth == 0:
            break
        depth += {'(': 1, ')': -1}.get(character, 0)
        if character == ',' and depth == 0:
            parameters.append(current)
            current = ''
        else:
            current += character
    parameters.append(current)
    bindings = r'asm\s*\("[^"]*"\)|UAC_REG\s*\(\w+\)'
    names = [re.findall(r'(\w+)\s*(?:\[[^]]*\])?$', re.sub(bindings, '', p).strip()) for p in parameters]
    return [found[0] for found in names if found and found[0] != 'void']


def kerneldoc_findings():
    """Functions whose comment is missing or doesn't follow kernel-doc."""
    findings = []
    texts = {}
    for path, function in functions():
        lines = texts.setdefault(path, path.read_text(encoding='latin-1').splitlines())
        where = f'{path.relative_to(CLASS)}:{function.start_line} {function.name}'
        comment = _comment_before(lines, function.start_line)
        if not comment.lstrip().startswith('/**') or f'{function.name}() - ' not in comment:
            findings.append(f'{where}: no kernel-doc comment')
            continue
        bound = any(word in parameter for parameter in function.parameters for word in ('asm', 'UAC_REG'))
        parameters = _parameter_names(lines, function) if bound else function.parameters
        for parameter in parameters:
            if f'@{parameter}:' not in comment:
                findings.append(f'{where}: @{parameter} not described')
        if not _returns_void(lines, function) and 'Return:' not in comment:
            findings.append(f'{where}: no Return: line')
    return findings


# The subsystems, lowest first (design §2, "Direction"): a file includes headers of its own folder and of
# folders below its own, never above. The glue, at the class's top level and in glue/, may include any of them.
LAYERS = ['common', 'model', 'ports', 'quirks', 'settings', 'front', 'codec', 'engine', 'clock', 'control', 'stream',
          'portmap', 'diag', 'binding', 'ahi', 'gui', 'glue']
GLUE_HEADER = 'usbaudio2.h'
GLUE_CLIENTS = {'', 'glue', 'gui'}    # only the glue and the GUI include the glue's header
NEPTUNE_SHARED = {'common.h', 'class_version.h', 'mui_base.h', 'debug.h'}   # classes/, for the glue and the GUI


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


def kind_findings():
    """The class's host files whose header doesn't say whether they are pure or ports (design §2, "Host"): the
    coverage gates go by it."""
    return [f'{path.relative_to(CLASS)}: the header says neither Pure nor Ports'
            for path in build.class_sources() if not build.file_kind(path)]


def error_name_findings():
    """The errors of model/uac_error.h without their row in binding/uac_bind.c's ErrorNames."""
    errors = re.findall(r'^\s*(UACERR_\w+)\s*(?:=\s*-?\d+)?\s*,?\s*(?:/\*|$)',
                        (CLASS / 'model' / 'uac_error.h').read_text(encoding='latin-1'), re.M)
    source = (CLASS / 'binding' / 'uac_bind.c').read_text(encoding='latin-1')
    table = re.search(r'ErrorNames\[\] =\s*\{(.*?)\};', source, re.S).group(1)
    named = set(re.findall(r'\[-?(UACERR_\w+)\] =', table))
    return [f'{error} has no name in ErrorNames' for error in errors if error not in named]

"""The code gates every class suite runs over its C: the user's code rules.

- Cyclomatic complexity at most 10 per function; at most 15 for a function in the suite's allow list, which
  gives the reason.
- No duplicated block, as lizard's duplicate detector reports them.
- A kernel-doc comment before every function: "name() - what it does", an "@param:" line for each
  parameter, and "Return:" unless it returns void.
- Every file a host build takes says in its header whether it is pure or ports: the coverage gates go by it.

Findings name files relative to Neptune's root.
"""
import pathlib
import re
import subprocess
import sys
import tempfile

import lizard

from clstest import framework, hostbuild

COMPLEXITY_LIMIT = 10
COMPLEXITY_ALLOWED = 15
# a parameter bound to a register: an LVO's `ULONG type asm("d0")`, a hook's `struct Hook *hook UAC_REG(a0)`
BINDING = r'asm\s*\("[^"]*"\)|\b[A-Z]+_REG\s*\(\w+\)'


def where(path, function=None):
    """A finding's place: the file from Neptune's root, and the function's line and name."""
    place = str(pathlib.Path(path).relative_to(framework.NEPTUNE))
    return f'{place}:{function.start_line} {function.name}' if function else place


class CodeGates:
    """The gates over one suite's files.

    @files: a callable that gives every C file the gates cover.
    @allow_list: the suite's complexity allow list (one "function reason" a line, # comments), or None.
    """

    def __init__(self, files, allow_list=None):
        self.files = files
        self.allow_list = allow_list

    def functions(self):
        """(file, lizard function) for every function in the gates' files."""
        for path in self.files():
            for function in lizard.analyze_file(str(path)).function_list:
                yield path, function

    def allowed(self):
        """Function name -> reason, from the allow list."""
        if not self.allow_list or not self.allow_list.exists():
            return {}
        entries = {}
        for line in self.allow_list.read_text().splitlines():
            if line.strip() and not line.startswith('#'):
                name, _, reason = line.partition(' ')
                entries[name] = reason.strip()
        return entries

    def complexity_findings(self):
        """Functions over their complexity limit."""
        allow = self.allowed()
        findings = []
        for path, function in self.functions():
            limit = COMPLEXITY_ALLOWED if function.name in allow else COMPLEXITY_LIMIT
            if function.cyclomatic_complexity > limit:
                findings.append(f'{where(path, function)}: complexity {function.cyclomatic_complexity} > {limit}')
        return findings

    def duplicate_findings(self):
        """Duplicated blocks of code lizard reports, one finding per block."""
        with tempfile.TemporaryDirectory() as scratch:
            copies = []
            for path in self.files():
                copy = pathlib.Path(scratch) / pathlib.Path(path).relative_to(framework.NEPTUNE)
                copy.parent.mkdir(parents=True, exist_ok=True)
                copy.write_text(without_initializers(path.read_text(encoding='latin-1')), encoding='latin-1')
                copies.append(str(copy))
            command = [sys.executable, '-m', 'lizard', '-Eduplicate', *copies]
            output = subprocess.run(command, capture_output=True, text=True).stdout
            report = output.split('Duplicates', 1)[-1].replace(scratch + '/', '')
        blocks = re.findall(r'Duplicate block:\n-+\n(.*?)\^', report, re.S)
        return [', '.join(line.strip() for line in block.strip().splitlines()) for block in blocks]

    def kerneldoc_findings(self):
        """Functions whose comment is missing or doesn't follow kernel-doc."""
        findings = []
        texts = {}
        for path, function in self.functions():
            lines = texts.setdefault(path, path.read_text(encoding='latin-1').splitlines())
            findings += kerneldoc_function(lines, function, where(path, function))
        return findings


def kind_findings(sources):
    """The host-built files whose header doesn't say whether they are pure or ports."""
    return [f'{where(path)}: the header says neither Pure nor Ports' for path in sources
            if not hostbuild.file_kind(path)]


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


def kerneldoc_function(lines, function, place):
    """One function's kernel-doc findings: its comment, each parameter described, its Return: line."""
    comment = _comment_before(lines, function.start_line)
    name = _defined_name(function)
    if not comment.lstrip().startswith('/**') or f'{name}() - ' not in comment:
        return [f'{place}: no kernel-doc comment']
    # lizard takes a bound parameter's binding for its name, and a parenthesised name's parameters wrongly:
    # read those names from the source instead
    bound = any('asm' in parameter or '_REG' in parameter for parameter in function.parameters)
    parameters = _parameter_names(lines, function) if bound or name != function.name else function.parameters
    # lizard reads Exec's (VOID) as a parameter named VOID
    parameters = [parameter for parameter in parameters if parameter != 'VOID']
    findings = [f'{place}: @{parameter} not described' for parameter in parameters
                if f'@{parameter}:' not in comment]
    if not _returns_void(lines, function, name) and 'Return:' not in comment:
        findings.append(f'{place}: no Return: line')
    return findings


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


def _defined_name(function):
    """The name a function is defined under. lizard reads a parenthesised one, `VOID (psdDoPipe)(...)`, the
    way a library defines a function its own headers make a macro, as `VOID( psdDoPipe`."""
    if '(' not in function.name:
        return function.name
    return re.findall(r'\w+', function.name)[-1]


def _returns_void(lines, function, name):
    """Whether the function's declaration says it returns void (or VOID, Exec's spelling)."""
    head = ' '.join(lines[function.start_line - 1:function.start_line + 1])
    plain = re.escape(name.split('::')[-1])
    return re.search(rf'\b(?:void|VOID)\s*(?:\(\s*)?{plain}\s*\)?\s*\(', head) is not None


def _parameter_names(lines, function):
    """A function's parameter names from its source: lizard takes the register binding of an LVO's or a
    hook entry's parameter for its name."""
    text = ' '.join(lines[function.start_line - 1:function.start_line + 5])
    name = re.escape(_defined_name(function).split('::')[-1])
    inside = text[re.search(rf'\b{name}\s*\)?\s*\(', text).end():]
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
    names = [re.findall(r'(\w+)\s*(?:\[[^]]*\])?$', re.sub(BINDING, '', p).strip()) for p in parameters]
    return [found[0] for found in names if found and found[0] != 'void']

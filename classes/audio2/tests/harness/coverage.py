"""Coverage of the class's files on the host build (test-strategy §11): gcovr, per file, with the gates:
90 % of lines and 80 % of branches in the pure files, 80 % of lines in the ports files."""
import json
import subprocess
import sys

from harness import build

PURE_LINES, PURE_BRANCHES, PORTS_LINES = 90.0, 80.0, 80.0


def clean():
    """Remove the counts of an earlier run, so a report covers this one."""
    for data in build.OUT.glob('*.gcda'):
        data.unlink()


def report():
    """Per class file: (lines %, branches %), from the coverage build's counts."""
    command = [sys.executable, '-m', 'gcovr', '--root', str(build.NEPTUNE), '--object-directory', str(build.OUT),
               '--filter', str(build.CLASS) + r'/(?!tests/)[^/]*(/[^/]*)?\.c$', '--json-summary', '-',
               '--gcov-ignore-errors=all']
    output = subprocess.run(command, capture_output=True, text=True, cwd=build.OUT)
    if output.returncode:
        raise RuntimeError('gcovr failed:\n' + output.stderr)
    summary = json.loads(output.stdout)
    return {entry['filename'].split('/')[-1]: (entry['line_percent'], entry['branch_percent'])
            for entry in summary['files']}


def ports_files():
    """The class's host files whose header says Ports (design §2, "Host"); the rest are held to the pure gates."""
    return {path.name for path in build.class_sources() if build.file_kind(path) == 'Ports'}


def findings(files):
    """The files below their gate."""
    failed = []
    ports = ports_files()
    for name, (lines, branches) in sorted(files.items()):
        if name in ports and lines < PORTS_LINES:
            failed.append(f'{name}: lines {lines:.1f} % < {PORTS_LINES} %')
        elif name not in ports and (lines < PURE_LINES or branches < PURE_BRANCHES):
            failed.append(f'{name}: lines {lines:.1f} %, branches {branches:.1f} % '
                          f'(gates {PURE_LINES} / {PURE_BRANCHES})')
    return failed

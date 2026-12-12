"""Coverage of a suite's files on its coverage build: gcovr, per file, with the gates: 90 % of lines and 80 %
of branches in the pure files, 80 % of lines in the ports files (a file's kind is what its header says)."""
import json
import subprocess
import sys

from clstest import framework

PURE_LINES, PURE_BRANCHES, PORTS_LINES = 90.0, 80.0, 80.0


def clean(out):
    """Remove the counts of an earlier run from the build folder, so a report covers this one."""
    for data in out.glob('*.gcda'):
        data.unlink()


def report(out, filters):
    """Per file a filter matches: (lines %, branches %), from the coverage build's counts in the build folder.
    Each filter is a regular expression over a file's absolute path, and starts with that path's first
    folder: gcovr takes one that doesn't for a path relative to the root."""
    options = [option for regex in filters for option in ('--filter', regex)]
    command = [sys.executable, '-m', 'gcovr', '--root', str(framework.NEPTUNE), '--object-directory', str(out),
               *options, '--json-summary', '-', '--gcov-ignore-errors=all']
    output = subprocess.run(command, capture_output=True, text=True, cwd=out)
    if output.returncode:
        raise RuntimeError('gcovr failed:\n' + output.stderr)
    summary = json.loads(output.stdout)
    return {entry['filename'].split('/')[-1]: (entry['line_percent'], whole(entry['branch_percent']))
            for entry in summary['files']}


def whole(percent):
    """A file's branch coverage; gcovr gives none for a file without a branch, which has none left uncovered."""
    return 100.0 if percent is None else percent


def findings(files, ports):
    """The files below their gate; ports names the files held to the ports gate, the rest are pure."""
    failed = []
    for name, (lines, branches) in sorted(files.items()):
        if name in ports and lines < PORTS_LINES:
            failed.append(f'{name}: lines {lines:.1f} % < {PORTS_LINES} %')
        elif name not in ports and (lines < PURE_LINES or branches < PURE_BRANCHES):
            failed.append(f'{name}: lines {lines:.1f} %, branches {branches:.1f} % '
                          f'(gates {PURE_LINES} / {PURE_BRANCHES})')
    return failed


def session_report(session, files, failed):
    """Write the per-file table and the files below their gate to pytest's terminal; fail the session on any."""
    reporter = session.config.pluginmanager.get_plugin('terminalreporter')
    reporter.write_sep('-', 'coverage (lines %, branches %)')
    for name, (lines, branches) in sorted(files.items()):
        reporter.write_line(f'{name:24} {lines:6.1f} {branches:6.1f}')
    for finding in failed:
        reporter.write_line('below the gate: ' + finding)
    if failed and session.exitstatus == 0:
        session.exitstatus = 1

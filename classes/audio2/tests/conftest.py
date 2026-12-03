"""The suite's pytest root (test-strategy §3): options, the host library, markers.

The host library is built with AddressSanitizer, whose runtime has to be the first library in the
process. When it isn't preloaded, the run starts itself again with it in LD_PRELOAD.
"""
import os
import sys

import pytest
from hypothesis import settings

sys.path.insert(0, os.path.dirname(__file__))

# seeded runs; in CI derandomised, so a run is repeatable (test-strategy §5)
settings.register_profile('ci', derandomize=True, deadline=None)
settings.register_profile('dev', deadline=None)
settings.load_profile('ci' if os.environ.get('CI') else 'dev')

from harness import build  # noqa: E402


def pytest_configure(config):
    """Run pytest again with the ASan runtime preloaded, unless it already is."""
    if os.environ.get('UAC_ASAN_PRELOADED'):
        return
    # the new process inherits the file descriptors: give back the terminal first
    capture = config.pluginmanager.getplugin('capturemanager')
    if capture:
        capture.stop_global_capturing()
    env = dict(os.environ)
    env['LD_PRELOAD'] = build.asan_runtime()
    env['UAC_ASAN_PRELOADED'] = '1'
    # Python itself leaks by design; the library's leaks are checked by its own tests
    env.setdefault('ASAN_OPTIONS', 'detect_leaks=0:abort_on_error=1')
    env.setdefault('UBSAN_OPTIONS', 'print_stacktrace=1:halt_on_error=1')
    os.execve(sys.executable, [sys.executable, '-m', 'pytest', *sys.argv[1:]], env)


def pytest_addoption(parser):
    parser.addoption('--update-golden', action='store_true',
                     help='write the golden dumps anew instead of comparing (review the diff)')
    group = parser.getgroup('amiga', 'the machine under test (the hw tiers)')
    group.addoption('--server', default='amiga-cm4', help='the amimcp server name (amiga-cm4, amiga-pi4)')
    group.addoption('--amimcp', default=str(build.NEPTUNE.parent / 'amimcp'), help="amimcp's checkout")
    group.addoption('--update-baselines', action='store_true',
                    help="seed the perf tier's baselines from this run instead of judging it (review the diff)")
    group.addoption('--cables', type=int, choices=(1, 2), default=2,
                    help="the loopback fixture's cables: 2 (outputs 1 and 2 into inputs 1 and 2) or 1 (output 1 only)")


@pytest.fixture(scope='session')
def device(request):
    """The Amiga under test with the class and its tools in RAM:uac2; only for run.sh hw, after the user agreed
    to the round (test-strategy §9). A class the machine runs from its installed place is let go for the round
    and loaded from there again after it."""
    if not os.environ.get('UAC_HW'):
        pytest.skip('a hardware tier: run.sh hw --tier <tier>')
    from harness import amiga
    machine = amiga.Device(amiga.client(request.config.getoption('--server'), request.config.getoption('--amimcp')))
    machine.install()
    installed = machine.rig('UNLOAD').number('removed') == 1
    yield machine
    machine.rig('UNLOAD')
    if installed:
        machine.rig('LOAD', f'FILE={amiga.INSTALLED}')


@pytest.fixture(scope='session')
def cables(request):
    """The loopback fixture's cables (test-strategy §9 loopback): 1 or 2."""
    return request.config.getoption('--cables')


@pytest.fixture(scope='session')
def baselines(request):
    """The machine's perf baselines (harness/baselines.py), written back after a seeding run."""
    from harness.baselines import Baselines
    kept = Baselines(request.config.getoption('--server'), request.config.getoption('--update-baselines'))
    yield kept
    kept.save()


@pytest.fixture(scope='session')
def host():
    """The host library, built if needed, behind its Python wrapper; the coverage build with UAC_COVERAGE=1."""
    from harness import host as host_module
    coverage = bool(os.environ.get('UAC_COVERAGE'))
    if coverage:
        from harness import coverage as coverage_module
        coverage_module.clean()
    _session['host'] = host_module.Host(build.library(coverage=coverage))
    return _session['host']


_session = {}


def pytest_sessionfinish(session, exitstatus):
    """With UAC_COVERAGE=1, report coverage per file and fail the run on a file below its gate."""
    if not os.environ.get('UAC_COVERAGE') or not os.environ.get('UAC_ASAN_PRELOADED'):
        return
    from harness import coverage
    if 'host' in _session:
        _session['host'].lib.uac_host_coverage_flush()
    files = coverage.report()
    reporter = session.config.pluginmanager.get_plugin('terminalreporter')
    reporter.write_sep('-', 'coverage (lines %, branches %)')
    for name, (lines, branches) in sorted(files.items()):
        reporter.write_line(f'{name:24} {lines:6.1f} {branches:6.1f}')
    failed = coverage.findings(files)
    for finding in failed:
        reporter.write_line('below the gate: ' + finding)
    if failed and session.exitstatus == 0:
        session.exitstatus = 1


@pytest.fixture(scope='session')
def update_golden(request):
    return request.config.getoption('--update-golden')

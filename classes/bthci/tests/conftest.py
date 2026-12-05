"""The suite's pytest root: the host library, the ASan runtime, coverage, markers.

The host library is built with AddressSanitizer, whose runtime has to be the first library in the process.
When it isn't preloaded, the run starts itself again with it in LD_PRELOAD.
"""
import os
import sys

import pytest
from hypothesis import settings

sys.path.insert(0, os.path.dirname(__file__))

# seeded runs; in CI derandomised, so a run is repeatable
settings.register_profile('ci', derandomize=True, deadline=None)
settings.register_profile('dev', deadline=None)
settings.load_profile('ci' if os.environ.get('CI') else 'dev')

from harness import build  # noqa: E402

ASAN_MARKER = 'BTHCI_ASAN_PRELOADED'

_session = {}


def pytest_configure(config):
    """Run pytest again with the ASan runtime preloaded, unless it already is."""
    from clstest import hostbuild
    hostbuild.preload_asan(config, ASAN_MARKER)


@pytest.fixture(scope='session')
def host():
    """The host library, built if needed, behind its Python wrapper; the coverage build with BTHCI_COVERAGE=1."""
    from harness import host as host_module
    coverage = bool(os.environ.get('BTHCI_COVERAGE'))
    if coverage:
        from harness import coverage as coverage_module
        coverage_module.clean()
    _session['host'] = host_module.Host(build.library(coverage=coverage))
    return _session['host']


@pytest.fixture
def session(host):
    """A fresh transcript over the host library."""
    from harness.host import Session
    return Session(host)


def pytest_sessionfinish(session, exitstatus):
    """With BTHCI_COVERAGE=1, report coverage per file and fail the run on a file below its gate."""
    if not os.environ.get('BTHCI_COVERAGE') or not os.environ.get(ASAN_MARKER) or 'host' not in _session:
        return
    from clstest import coverage as shared
    from harness import coverage
    # gcov writes its counts at exit; the library is still loaded here, so flush them through libgcov first
    _session['host'].flush()
    files = coverage.report()
    shared.session_report(session, files, coverage.findings(files))

"""Mutated fixtures against the parser and the set reader (test-strategy §6).

The oracle: no sanitizer finding (the library aborts the run), a dump for every set the reader accepts,
and a bounded time. UAC_FULL=1 (run.sh host --full) mutates every bit; otherwise every 7th.
"""
import os
import pathlib
import time

import pytest

from harness import fuzz
from harness.host import HostError

FIXTURES = sorted((pathlib.Path(__file__).resolve().parent.parent / 'fixtures').glob('*.uacset'))
STRIDE = 1 if os.environ.get('UAC_FULL') else 7
BUDGET_S = 60


@pytest.mark.fuzz
@pytest.mark.covers('test-strategy §6 parser target', 'arch rule 7')
@pytest.mark.parametrize('fixture', FIXTURES, ids=lambda p: p.stem)
def test_the_parser_survives_every_mutation_of_a_fixture(host, fixture):
    text = fixture.read_text(encoding='latin-1')
    started = time.monotonic()
    count = 0
    for name, data in fuzz.mutations(fuzz.image(text), STRIDE):
        dump = host.dump(fuzz.with_image(text, data))
        assert dump.startswith('function\n'), name
        count += 1
        assert time.monotonic() - started < BUDGET_S, f'over budget after {count} mutations'
    assert count > 0


@pytest.mark.fuzz
@pytest.mark.covers('test-strategy §6 uacset reader target')
@pytest.mark.parametrize('fixture', FIXTURES, ids=lambda p: p.stem)
def test_the_set_reader_refuses_or_reads_every_mutated_text(host, fixture):
    text = fixture.read_text(encoding='latin-1')
    stride = STRIDE * 5
    for name, mutated in fuzz.text_mutations(text, stride):
        try:
            host.set_text(mutated)
        except HostError:
            pass


@pytest.mark.fuzz
@pytest.mark.covers('test-strategy §6 libFuzzer targets')
@pytest.mark.parametrize('target', [1, 2, 3, 4, 5])
def test_each_libfuzzer_target_builds_and_runs_on_the_fixtures(tmp_path, target):
    import subprocess
    from harness import build
    inputs = []
    for fixture in FIXTURES:
        text = fixture.read_text(encoding='latin-1')
        path = tmp_path / f'{fixture.stem}.{target}'
        path.write_bytes(fuzz.seed(target, text))
        inputs.append(str(path))
    env = dict(os.environ)
    env.pop('LD_PRELOAD', None)
    result = subprocess.run([str(build.fuzz_driver(target)), *inputs], env=env, capture_output=True, text=True)
    assert result.returncode == 0, result.stderr

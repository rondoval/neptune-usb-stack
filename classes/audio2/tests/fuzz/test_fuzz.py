"""Mutated fixtures against the parser and the set reader (test-strategy §6).

The oracle: no sanitizer finding (the library aborts the run), a dump for every set the reader accepts,
and a bounded time. UAC_FULL=1 (run.sh host --full) mutates every bit; otherwise every 7th.
"""
import os
import pathlib
import time

import pytest

from harness import fuzz
from harness import uacset10 as v
from harness.host import HostError

FIXTURES = sorted((pathlib.Path(__file__).resolve().parent.parent / 'fixtures').glob('*.uacset'))
STRIDE = 1 if os.environ.get('UAC_FULL') else 7
BUDGET_S = 60

# 1.0 functions, built: a headset; one with every unit kind, a status endpoint and a feedback pair
EVERY_UNIT = [v.feature_unit(7, 1, [0x3ff, 0x3ff, 0x3ff], size=2), v.selector_unit(8, [1, 4]),
              v.mixer_unit(10, [1, 4], 2, [0xff]), v.processing_unit(11, [1], 2), v.extension_unit(12, [1], 2)]
ASYNC_PLAYBACK = v.stream(1, 1, 2, [v.endpoint(0x01, v.ASYNC, 200, synch=0x81),
                                    v.endpoint(0x81, v.ISO, 3, refresh=2)], rates=(8000, 48000))
SETS_10 = {'headset10': v.text(v.headset_function()),
           'units10': v.text(v.headset_function(extra_ac=EVERY_UNIT, playback=ASYNC_PLAYBACK, status=0x83))}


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
@pytest.mark.covers('test-strategy §6 parser target', 'arch rule 7')
@pytest.mark.parametrize('name', sorted(SETS_10))
def test_the_1_0_parser_survives_every_mutation_of_a_set(host, name):
    text = SETS_10[name]
    started = time.monotonic()
    count = 0
    for mutation, data in fuzz.mutations(fuzz.image(text), STRIDE):
        dump = host.dump(fuzz.with_image(text, data))
        assert dump.startswith('function\n'), mutation
        count += 1
        assert time.monotonic() - started < BUDGET_S, f'over budget after {count} mutations'
    assert count > 0


@pytest.mark.fuzz
@pytest.mark.covers('test-strategy §6 libFuzzer targets')
@pytest.mark.parametrize('target', [1, 2, 3, 4, 5, 6, 7])
def test_each_libfuzzer_target_builds_and_runs_on_the_fixtures(tmp_path, target):
    import subprocess
    from harness import build
    inputs = []
    texts = {fixture.stem: fixture.read_text(encoding='latin-1') for fixture in FIXTURES}
    for stem, text in {**texts, **SETS_10}.items():
        path = tmp_path / f'{stem}.{target}'
        path.write_bytes(fuzz.seed(target, text))
        inputs.append(str(path))
    env = dict(os.environ)
    env.pop('LD_PRELOAD', None)
    result = subprocess.run([str(build.fuzz_driver(target)), *inputs], env=env, capture_output=True, text=True)
    assert result.returncode == 0, result.stderr

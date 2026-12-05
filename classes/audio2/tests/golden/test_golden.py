"""Each fixture's dump and device summary against their golden files (test-strategy §5); --update-golden writes
them."""
import pathlib
import re

import pytest

FIXTURES = pathlib.Path(__file__).resolve().parent.parent / 'fixtures'


def comparable(dump):
    """The dump with what depends on the host's pointer size masked: the model's and the clock table's size."""
    return re.sub(r'(model|table) \d+ bytes', r'\1 N bytes', dump)


@pytest.mark.golden
@pytest.mark.covers('design §15.2', 'test-strategy §5 golden')
@pytest.mark.parametrize('fixture', sorted(FIXTURES.glob('*.uacset')), ids=lambda p: p.stem)
def test_the_dump_of_a_fixture_matches_its_golden_file(host, update_golden, fixture):
    dump = host.dump(fixture.read_text(encoding='latin-1'))
    golden = fixture.with_suffix('.dump')
    if update_golden or not golden.exists():
        golden.write_text(dump, encoding='latin-1')
        if not update_golden:
            pytest.fail(f'{golden.name} did not exist; written, review it')
    assert comparable(dump) == comparable(golden.read_text(encoding='latin-1'))


@pytest.mark.golden
@pytest.mark.covers('design §15.4', 'test-strategy §5 golden')
@pytest.mark.parametrize('fixture', sorted(FIXTURES.glob('*.uacset')), ids=lambda p: p.stem)
def test_the_summary_of_a_fixture_matches_its_golden_file(host, update_golden, fixture):
    summary = host.dump(fixture.read_text(encoding='latin-1'), summary=True)
    golden = fixture.with_suffix('.summary')
    if update_golden or not golden.exists():
        golden.write_text(summary, encoding='latin-1')
        if not update_golden:
            pytest.fail(f'{golden.name} did not exist; written, review it')
    assert summary == golden.read_text(encoding='latin-1')


@pytest.fixture(scope='module')
def m68k_dumps():
    from harness import m68k
    why = m68k.available()
    if why:
        pytest.skip(f'm68k leg: {why}')
    return m68k.dumps(sorted(FIXTURES.glob('*.uacset')))


@pytest.mark.golden
@pytest.mark.covers('test-strategy §4 m68k leg', 'test-strategy §5 golden')
@pytest.mark.parametrize('fixture', sorted(FIXTURES.glob('*.uacset')), ids=lambda p: p.stem)
def test_the_m68k_build_dumps_each_fixture_as_the_host_does(m68k_dumps, fixture):
    golden = fixture.with_suffix('.dump').read_text(encoding='latin-1')
    assert comparable(m68k_dumps[fixture.name]) == comparable(golden)


@pytest.fixture(scope='module')
def m68k_summaries():
    from harness import m68k
    why = m68k.available()
    if why:
        pytest.skip(f'm68k leg: {why}')
    return m68k.dumps(sorted(FIXTURES.glob('*.uacset')), summary=True)


@pytest.mark.golden
@pytest.mark.covers('test-strategy §4 m68k leg', 'design §15.4')
@pytest.mark.parametrize('fixture', sorted(FIXTURES.glob('*.uacset')), ids=lambda p: p.stem)
def test_the_m68k_build_summarises_each_fixture_as_the_host_does(m68k_summaries, fixture):
    assert m68k_summaries[fixture.name] == fixture.with_suffix('.summary').read_text(encoding='latin-1')

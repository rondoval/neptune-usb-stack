"""The clock-source setting (design §14.1, §6.2, behaviour §4): a selector the setting names is followed to the
chosen source at bind and put on its pin as the first stream opens, a selector without a choice keeps its own
pin and is never written, the quirk "no selector writes" ignores the choice, a selector that doesn't take the
pin is counted."""
import pytest

from harness import uacset as u

SELECTOR, INTERNAL, EXTERNAL = 8, 9, 10
SELECTOR_INDEX = SELECTOR << 8                          # on the AudioControl interface 0
SELECTOR_VALUE = 0x0100                                 # the clock selector control
NO_SELECTOR_WRITE = 1 << 1
CLOCKS = [u.clock_source(EXTERNAL), u.clock_selector(SELECTOR, [INTERNAL, EXTERNAL])]
PATHS = [u.input_terminal(1, 0x0101, SELECTOR, 2, config=0x3), u.feature_unit(2, 1, [0x0f, 0, 0]),
         u.output_terminal(3, 0x0301, 2, SELECTOR),
         u.input_terminal(4, 0x0201, SELECTOR, 2, config=0x3), u.feature_unit(5, 4, [0x0f, 0, 0]),
         u.output_terminal(6, 0x0101, 5, SELECTOR)]
SET = u.text(u.stereo_function(paths=PATHS, extra_ac=CLOCKS),
             replies=u.clock_replies(INTERNAL, [48000]) + u.clock_replies(EXTERNAL, [44100, 48000]))
OPEN = 'open 0adc0000 48000'


@pytest.fixture
def chosen(host):
    """Choose clock sources for one test; none after it."""
    yield host.choose_clock
    host.choose_clock()
    host.force()


def selector_writes(log):
    return [r for r in log if r.kind == 'set' and (r.value, r.index) == (SELECTOR_VALUE, SELECTOR_INDEX)]


def domain_line(dump):
    return next(item for item in dump.items('clocks') if item.startswith('source'))


@pytest.mark.scenario
@pytest.mark.covers('design §14.1 clock source', 'behaviour §4 selectors')
def test_without_a_choice_a_selector_keeps_its_own_pin_and_is_never_written(host, chosen):
    _, log, dump, _, _ = host.pair(SET, [OPEN, 'start', 'stop', 'close'])
    assert domain_line(dump).startswith(f'source {INTERNAL} path {SELECTOR}:1 ')
    assert selector_writes(log) == []


@pytest.mark.scenario
@pytest.mark.covers('design §14.1 clock source', 'design §6.2', 'behaviour §4 selectors')
def test_a_chosen_source_is_followed_at_bind_and_its_pin_written_as_the_first_stream_opens(host, chosen):
    chosen([(SELECTOR, EXTERNAL)])
    results, log, dump, _, _ = host.pair(SET, [OPEN, 'start', 'stop', 'close', OPEN])
    assert results[0][1] == 0, results
    assert domain_line(dump).startswith(f'source {EXTERNAL} path {SELECTOR}:2 chosen ')
    assert 'rates 44100 48000' in dump.text
    writes = selector_writes(log)
    assert [w.length for w in writes] == [1, 1], 'one byte, at each first open'


@pytest.mark.scenario
@pytest.mark.covers('design §14.1 clock source', 'behaviour §4 never write a clock selector')
def test_the_quirk_no_selector_writes_ignores_the_choice(host, chosen):
    chosen([(SELECTOR, EXTERNAL)])
    host.force(on=NO_SELECTOR_WRITE)
    _, log, dump, _, _ = host.pair(SET, [OPEN, 'close'])
    assert domain_line(dump).startswith(f'source {INTERNAL} path {SELECTOR}:1 ')
    assert selector_writes(log) == []


@pytest.mark.scenario
@pytest.mark.covers('design §6.2', 'behaviour §4 selectors')
def test_a_selector_that_does_not_take_the_chosen_pin_is_counted_and_the_stream_opens(host, chosen):
    chosen([(SELECTOR, EXTERNAL)])
    results, _, dump, _, _ = host.pair(SET, [OPEN, 'close'], scenario=f'set 01 0100 0800 * !4\n')
    assert results[0][1] == 0, 'the stream still opens'
    assert ' unselected 1' in domain_line(dump)


@pytest.mark.scenario
@pytest.mark.covers('design §14.6 clock')
def test_the_status_page_says_the_source_was_chosen(host, chosen):
    chosen([(SELECTOR, EXTERNAL)])
    _, text, _ = host.status(SET, ['status'])
    assert f'  source {EXTERNAL}: 48000 Hz' in text and '\n    by the setting,' in text

"""The stream service on the simulated device (design §8.5, §10.3): what open, start, stop and close send and do,
in which order, per sync mode and quirk; and a failure at each open step undone."""
import pathlib

import pytest

from harness import uacset as u

FIXTURES = pathlib.Path(__file__).resolve().parent.parent / 'fixtures'
UMC = (FIXTURES / 'umc204hd-fw1.12.uacset').read_text(encoding='latin-1')
PREFER_IMPLICIT, CLOCK_FIXED, SLOW_CLOCK, NEVER_ALT0, NO_PITCH = 1 << 9, 1 << 2, 1 << 3, 1 << 16, 1 << 14
OUT_NOMINAL, OUT_EXPLICIT, OUT_IMPLICIT, FEEDBACK, PARTNER = 0, 1, 2, 3, 4
CYCLE = ['open 0adc0000 48000', 'start', 'stop', 'close']
NOT_OPEN, BUSY, NO_MODE, CLOCK, ALTERNATE, ISO, NO_MEMORY = -7, -13, -14, -10, -11, -12, -2


@pytest.fixture
def forced(host):
    """Force quirk bits for one test; cleared after it."""
    yield host.force
    host.force(0, 0)


def steps(log):
    """The request log in words: ('clock get'), ('interface 1 2'), ('iso start 01')..."""
    words = []
    for request in log:
        if request.kind == 'iso':
            words.append(f'iso {request.operation} {request.endpoint:02x}')
        elif request.kind == 'interface':
            words.append(f'interface {request.interface} {request.alternate}')
        elif request.kind in ('get', 'set'):
            words.append(f'{request.kind} {request.value:04x} {request.index:04x}')
        else:
            words.append(f'delay {request.milliseconds}')
    return words


def stereo(playback, vendor=0x1234, product=0x5678):
    play = [u.interface(1, 0, 0, subclass=2), *playback]
    return u.text(u.stereo_function(playback=play), vendor=vendor, product=product,
                  replies=u.clock_replies(9, [44100, 48000], current=44100))


ADAPTIVE = [*u.streaming_alternate(1, 1, 1, 2, 2, 16, [u.endpoint(0x01, u.ADAPTIVE_OUT, 400)])]
WITH_PITCH = [*u.streaming_alternate(1, 1, 1, 2, 2, 16, [u.endpoint(0x01, u.ADAPTIVE_OUT, 400)],
                                     cs=u.cs_endpoint(controls=0x03))]


@pytest.mark.scenario
@pytest.mark.covers('design §8.5 open', 'design §6.2', 'behaviour §8 order of set-up [2][3]')
def test_an_explicit_pair_opens_clock_first_then_its_alternate_and_both_endpoints(host):
    results, log, _, _, released = host.pair(UMC, CYCLE)
    assert results == [('open', 0, 48000), ('start', 0, 0), ('stop', 0, 0), ('close', 0, 0)]
    # the feature units' requests are the controls' at open (tests in scenario/test_controls.py)
    assert [w for w in steps(log) if not w.endswith((' 0a00', ' 0b00'))] == [
        'get 0100 2900', 'set 0100 2900', 'get 0100 2900', 'get 0200 2900',
        'interface 1 2', 'interface 2 1', 'iso alloc 01', 'iso alloc 81', 'iso alloc 82',
        'iso start 01', 'iso start 81',
        'iso stop 81', 'iso stop 01',
        'iso free 82', 'iso free 81', 'iso free 01', 'interface 1 0', 'interface 2 0'], \
        'the record half opens too; its endpoint stays idle while nothing records'
    assert all(value == 0 for value in released.values())


@pytest.mark.scenario
@pytest.mark.covers('design §8.5 start', 'design §9.5', 'UACQ_PLAYBACK_FIRST', 'behaviour §6 playback-first start')
def test_an_implicit_pair_opens_both_interfaces_and_starts_playback_first(host, forced):
    forced(PREFER_IMPLICIT, 0)
    _, log, dump, _, _ = host.pair(UMC, ['open 0adc0001 96000', 'start', 'stop', 'close'])
    words = steps(log)
    assert words[words.index('interface 1 1') + 1] == 'interface 2 1'
    started = [w for w in words if w.startswith('iso start')]
    stopped = [w for w in words if w.startswith('iso stop')]
    assert started == ['iso start 01', 'iso start 82'] and stopped == ['iso stop 82', 'iso stop 01']
    assert words[-2:] == ['interface 1 0', 'interface 2 0']


@pytest.mark.scenario
@pytest.mark.covers('design §8.5', 'design §9.3 nominal')
def test_an_adaptive_pair_runs_one_endpoint_and_skips_a_rate_already_set(host):
    _, log, _, _, _ = host.pair(stereo(ADAPTIVE), ['open 0adc0000 44100', 'start', 'close'])
    words = steps(log)
    assert 'set 0100 0900' not in words
    assert [w for w in words if w.startswith('iso alloc')] == ['iso alloc 01', 'iso alloc 82'], \
        'the data endpoint and no feedback; 82 is the record half'


@pytest.mark.scenario
@pytest.mark.covers('design §11.3 rates')
def test_a_rate_the_mode_lacks_opens_at_the_nearest_listed(host):
    results, _, _, _, _ = host.pair(UMC, ['open 0adc0000 50000', 'close'])
    assert results[0] == ('open', 0, 48000)


@pytest.mark.scenario
@pytest.mark.covers('design §10.3', 'design §17.2 pattern 6')
def test_a_pair_open_twice_is_refused_and_commands_without_an_open_pair_too(host):
    results, _, _, _, _ = host.pair(UMC, ['start', 'open 0adc0000 48000', 'open 0adc0001 48000', 'close', 'close',
                                          'open 0adc7777 48000'])
    assert [r[1] for r in results] == [NOT_OPEN, 0, BUSY, 0, NOT_OPEN, NO_MODE]


@pytest.mark.scenario
@pytest.mark.covers('design §10.4 release')
def test_a_pair_left_open_is_closed_at_release_and_nothing_is_left(host):
    _, log, dump, lines, released = host.pair(UMC, ['open 0adc0000 48000', 'start'])
    assert any('a pair still open was closed' in line for line in lines)
    pair = dump.open_pairs()[0]
    assert (pair['state'], pair['rate'], pair['interface'], pair['alternate'], pair['pacing']) == \
        ('running', 48000, 1, 2, 'explicit')
    assert pair['ring'] > pair['low_water'] > 0
    assert all(value == 0 for value in released.values())


FAILURES = [
    ('clock', 'set 01 0100 2900 * !4', CLOCK, []),
    ('alternate', 'interface 1 * !4', ALTERNATE, []),
]


@pytest.mark.scenario
@pytest.mark.covers('design §8.5', 'arch rule 8', 'test-strategy §7 failure at each step')
@pytest.mark.parametrize('name, rule, error, undone', FAILURES, ids=[f[0] for f in FAILURES])
def test_a_failed_open_step_undoes_what_was_done(host, name, rule, error, undone):
    results, log, _, _, released = host.pair(UMC, ['open 0adc0000 48000'], scenario=rule)
    assert results[0][1] == error
    words = steps(log)
    assert not any(w.startswith('iso') for w in words)
    assert all(word in words for word in undone)
    assert all(value == 0 for value in released.values())


@pytest.mark.scenario
@pytest.mark.covers('design §8.5', 'arch rule 8')
def test_handlers_that_cannot_be_had_undo_the_open(host):
    results, log, _, _, released = host.pair(UMC, ['open 0adc0000 48000', 'open 0adc0000 48000'], fail_iso=True)
    assert [r[1] for r in results] == [ISO, ISO]
    assert steps(log).count('interface 1 0') == 2
    assert all(value == 0 for value in released.values())


@pytest.mark.scenario
@pytest.mark.covers('UACQ_LEGACY_ORDER', 'behaviour §8 two 2.0 devices need the [1] order')
def test_a_device_with_the_legacy_order_selects_its_alternate_before_the_clock(host):
    _, log, _, _, _ = host.pair(stereo(ADAPTIVE, vendor=0x054c, product=0x0b8c), ['open 0adc0000 48000', 'close'])
    words = steps(log)
    assert words.index('interface 1 1') < words.index('set 0100 0900')


@pytest.mark.scenario
@pytest.mark.covers('UACQ_CLOCK_FIXED', 'design §6.2')
def test_a_fixed_clock_gets_no_rate_request(host, forced):
    forced(CLOCK_FIXED, 0)
    _, log, _, _, _ = host.pair(stereo(ADAPTIVE), ['open 0adc0000 48000', 'close'])
    assert not any(w == 'set 0100 0900' for w in steps(log)), 'no SAM_FREQ SET to the clock source, entity 9'


@pytest.mark.scenario
@pytest.mark.covers('UACQ_SLOW_CLOCK', 'behaviour §4', 'design §6.2')
def test_a_slow_clock_is_polled_until_valid(host, forced):
    forced(SLOW_CLOCK, 0)
    # invalid four times: once at bind, then three times at open
    rules = 'get 01 0200 0900 4 00\nget 01 0200 0900 * 01'
    _, log, dump, _, _ = host.pair(stereo(ADAPTIVE), ['open 0adc0000 48000', 'close'], scenario=rules)
    words = steps(log)
    assert words.count('get 0200 0900') == 4
    assert words.count('delay 100') == 3


@pytest.mark.scenario
@pytest.mark.covers('UACQ_SLOW_CLOCK', 'behaviour §4 a failed validity request ends the poll', 'design §6.2')
def test_a_slow_clock_whose_validity_read_fails_is_not_polled(host, forced):
    """A failed validity read ends the poll at once: the source counts as invalid, and the open goes on without
    fifty reads and five seconds of waiting."""
    forced(SLOW_CLOCK, 0)
    _, log, dump, _, _ = host.pair(stereo(ADAPTIVE), ['open 0adc0000 48000', 'close'],
                                   scenario='get 01 0200 0900 * !4')
    words = steps(log)
    assert words.count('get 0200 0900') == 1 and words.count('delay 100') == 0, 'one read at open, no poll'
    assert ' invalid invalid at open 1' in next(i for i in dump.items('clocks') if i.startswith('source'))


@pytest.mark.scenario
@pytest.mark.covers('design §6.2 read back', 'arch §7.3')
def test_a_rate_that_reads_back_otherwise_is_counted_in_the_dump(host):
    """A device whose CUR stays at 44.1 kHz after a SET of 48 kHz: the open goes on, the mismatch counted."""
    _, log, dump, _, _ = host.pair(stereo(ADAPTIVE), ['open 0adc0000 48000', 'close'],
                                   scenario='get 01 0100 0900 * 44 ac 00 00')
    assert 'set 0100 0900' in steps(log)
    assert 'mismatches 1' in next(i for i in dump.items('clocks') if i.startswith('source'))


@pytest.mark.scenario
@pytest.mark.covers('UACQ_NEVER_ALT0', 'behaviour §8 stopping')
def test_never_alternate_0_leaves_the_alternate_at_close(host, forced):
    forced(NEVER_ALT0, 0)
    _, log, _, _, _ = host.pair(stereo(ADAPTIVE), ['open 0adc0000 48000', 'close'])
    assert 'interface 1 0' not in steps(log)


@pytest.mark.scenario
@pytest.mark.covers('behaviour §8 pitch enable', 'design §8.5 open', 'UACQ_NO_PITCH')
def test_pitch_is_enabled_before_the_clock_unless_the_quirk_says_no(host, forced):
    _, log, _, _, _ = host.pair(stereo(WITH_PITCH), ['open 0adc0000 48000', 'close'])
    words = steps(log)
    assert words.index('set 0100 0001') < words.index('set 0100 0900')
    forced(NO_PITCH, 0)
    _, log, _, _, _ = host.pair(stereo(WITH_PITCH), ['open 0adc0000 48000', 'close'])
    assert 'set 0100 0001' not in steps(log)


@pytest.mark.scenario
@pytest.mark.covers('design §8.3 no partner: paced at the nominal rate')
def test_an_asynchronous_playback_paced_at_the_nominal_rate_says_it_will_drift(host):
    alone = u.text(u.stereo_function(playback=[u.interface(1, 0, 0, subclass=2),
                                               *u.streaming_alternate(1, 1, 1, 2, 2, 16,
                                                                      [u.endpoint(0x01, u.ASYNC_OUT, 400)])]),
                   replies=u.clock_replies(9, [48000]))
    _, _, _, log, _ = host.pair(alone, ['open 0adc0000 48000', 'close'])
    assert any('will drift' in line for line in log), log
    _, _, _, log, _ = host.pair(u.text(u.stereo_function(), replies=u.clock_replies(9, [48000])),
                                ['open 0adc0000 48000', 'close'])
    assert not any('will drift' in line for line in log), 'an adaptive playback follows the host'


FULL_RESETUP, VALID_ALTS = 1 << 15, 1 << 7
VALID_READABLE = 0x04                       # the AS interface's valid alternate settings control, read-only
VALID_GET = (0x0200, 0x0001)                # its CUR: wValue (control 2), wIndex (interface 1)


@pytest.mark.scenario
@pytest.mark.covers('UACQ_FULL_RESETUP', 'design §8.5 start', 'behaviour §8 full re-setup')
def test_with_full_re_setup_a_restart_sets_the_stream_up_again(host, forced):
    restart = ['open 0adc0000 48000', 'start', 'stop', 'start', 'stop', 'close']
    _, plain, _, _, released = host.pair(UMC, restart)
    forced(FULL_RESETUP, 0)
    _, again, _, _, released_again = host.pair(UMC, restart)
    words, redone = steps(plain), steps(again)
    second = lambda log: log[log.index('iso stop 01') + 1:]         # noqa: E731 - what the restart sent
    assert 'interface 1 0' not in second(words)[:-2], 'no re-setup without the quirk'
    restarted = second(redone)
    assert restarted.index('interface 1 0') < restarted.index('interface 1 2') < restarted.index('iso alloc 01') < \
        restarted.index('iso start 01'), f'alternate 0, the rate, the alternate and the handlers again: {restarted}'
    assert any(word.startswith('set 0100') for word in restarted[:restarted.index('interface 1 2')]), 'the rate again'
    assert released['iso'] == released_again['iso'] == 0 and released_again['blocks'] == 0


RESTART = ['open 0adc0000 48000', 'start', 'stop', 'start']
DYING = -6


@pytest.mark.scenario
@pytest.mark.covers('UACQ_FULL_RESETUP', 'design §8.5 start', 'design §17.2 pattern 8')
def test_a_re_setup_that_fails_leaves_nothing_held_and_close_undoes_only_what_is_left(host, forced):
    """The restart's SET_INTERFACE fails after the rate was set again: the steps it ran are undone once, and close
    neither closes the clock domain again nor sends alternate 0 for an alternate it doesn't hold."""
    forced(FULL_RESETUP, 0)
    refused = 'interface 1 1 ignore\ninterface 1 * !4\n'
    results, log, _, _, released = host.pair(UMC, RESTART + ['close'], scenario=refused)
    assert results[3] == ('start', ALTERNATE, 0)
    words = steps(log)
    after = words[words.index('iso stop 01') + 1:]
    assert after.count('interface 1 0') == 1, f'alternate 0 once, as the re-setup undid the open: {after}'
    assert released['iso'] == 0 and released['blocks'] == 0


@pytest.mark.scenario
@pytest.mark.covers('UACQ_FULL_RESETUP', 'design §8.5 start')
def test_a_start_after_a_failed_re_setup_tries_the_re_setup_again(host, forced):
    forced(FULL_RESETUP, 0)
    once = 'interface 1 1 ignore\ninterface 1 2 !4\n'          # the restart's alternate 0 and alternate fail
    results, log, _, _, _ = host.pair(UMC, RESTART + ['start', 'stop', 'close'], scenario=once)
    assert results[3][1] == ALTERNATE and results[4] == ('start', 0, 0)
    words = steps(log)
    restarts = words[words.index('iso stop 01') + 1:]
    retried = max(i for i, w in enumerate(restarts) if w == 'interface 1 2')
    assert restarts.count('interface 1 2') == 2, f'the alternate refused, then selected again: {restarts}'
    assert 'iso start 01' in restarts[retried:], f'set up in full again, then started: {restarts}'


@pytest.mark.scenario
@pytest.mark.covers('UACQ_FULL_RESETUP', 'UACQ_VALID_ALTS', 'design §8.5 start')
def test_with_valid_alternates_a_re_setup_keeps_the_plan_and_the_rings(host, forced):
    """At the same rate the valid alternates are the same: the restart sets the rate and the alternate again, but
    neither reads them again nor makes the engine anew under AHI's settings."""
    forced(FULL_RESETUP | VALID_ALTS, 0)
    _, log, _, _, released = host.pair(two_alternates(valid=[1, 0x06]), RESTART + ['stop', 'close'])
    words = steps(log)
    restarted = words[words.index('iso stop 01') + 1:]
    assert words.count('get 0200 0001') == 1, 'the valid alternates read once, at the open'
    assert 'interface 1 0' in restarted and any(w.startswith('set 0100') for w in restarted), restarted
    assert released['blocks'] == 0


def two_alternates(controls=VALID_READABLE, valid=None):
    """A playback stream with two alternates of one format, its valid alternate settings readable; @valid the
    device's answer, a length byte and the bits."""
    play = [u.interface(1, 0, 0, subclass=2),
            *u.streaming_alternate(1, 1, 1, 2, 2, 16, [u.endpoint(0x01, u.ADAPTIVE_OUT, 200)], controls=controls),
            *u.streaming_alternate(1, 2, 1, 2, 2, 16, [u.endpoint(0x01, u.ADAPTIVE_OUT, 400)], controls=controls)]
    replies = u.clock_replies(9, [48000]) + ([(0x01, *VALID_GET, bytes(valid))] if valid else [])
    return u.text(u.stereo_function(playback=play), replies=replies)


def chosen(log):
    return [word for word in steps(log) if word.startswith('interface 1 ') and not word.endswith(' 0')]


@pytest.mark.scenario
@pytest.mark.covers('UACQ_VALID_ALTS', 'design §8.2', 'behaviour §5 valid alternate settings')
def test_valid_alternates_are_read_after_the_rate_and_the_invalid_ones_left_out(host, forced):
    _, tie, _, _, _ = host.pair(two_alternates(valid=[1, 0x06]), ['open 0adc0000 48000', 'close'])
    best = chosen(tie)
    other = 'interface 1 1' if best == ['interface 1 2'] else 'interface 1 2'
    keep = 0x02 if other == 'interface 1 1' else 0x04
    forced(VALID_ALTS, 0)
    _, marked, _, _, _ = host.pair(two_alternates(valid=[1, keep]), ['open 0adc0000 48000', 'close'])
    _, none, _, _, _ = host.pair(two_alternates(valid=[1, 0x01]), ['open 0adc0000 48000', 'close'])
    assert chosen(marked) == [other], 'the alternate the device marks invalid is left out'
    assert chosen(none) == best, 'a bitmap that leaves none valid is a firmware bug: all are kept'
    words = steps(marked)
    assert words.index('get 0200 0001') > max(i for i, w in enumerate(words) if w.endswith(' 0900')), \
        'read after the clock step: the rate set, or read as already in force'


@pytest.mark.scenario
@pytest.mark.covers('behaviour §6 Flow 8', 'design §9.5 failed', 'design §13.3')
def test_an_implicit_partner_s_failed_intervals_count_as_nominal(host, forced):
    """A device that returns capture transfers in error (Flow 8): the pacer takes the nominal count for each, so the
    frames they claimed don't move the measured clock."""
    forced(PREFER_IMPLICIT, 0)
    _, text, _ = host.status(UMC, ['open 0adc0001 48000', 'start', 'status', 'partner 7 2000 fail', 'status',
                                   'close'])
    import re
    assert re.findall(r'device clock ([^\n]*)', text) == ['measuring', '48000.0 Hz, +0 ppm'], text


@pytest.mark.scenario
@pytest.mark.covers('behaviour §6 empty IN packet', 'design §9.5 failed')
def test_an_implicit_partner_s_empty_intervals_count_as_nominal(host, forced):
    """An IN packet that brings no frame paces a nominal OUT packet (behaviour §6), as a failed one does: the
    pacer takes the nominal count for each, so the measured clock doesn't move."""
    forced(PREFER_IMPLICIT, 0)
    _, text, _ = host.status(UMC, ['open 0adc0001 48000', 'start', 'status', 'partner 0 2000', 'status', 'close'])
    import re
    assert re.findall(r'device clock ([^\n]*)', text) == ['measuring', '48000.0 Hz, +0 ppm'], text


@pytest.mark.scenario
@pytest.mark.covers('design §9.7 a cause with no request out')
def test_a_cause_with_no_pass_asked_for_leaves_the_pass_length_s_fraction(host):
    """At 48 kHz and a player rate of 49 Hz a pass is 979.59 frames, its fraction carried from pass to pass. A
    cause with no request out makes no pass, and must not move the fraction on either."""
    results, _, _ = host.status(UMC, ['open 0adc0000 48000', 'start 49', 'mix', 'mix', 'close'])
    assert [number for verb, _, number in results if verb == 'mix'] == [0, 0], results

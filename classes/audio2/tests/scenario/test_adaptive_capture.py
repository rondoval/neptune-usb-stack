"""An adaptive capture with an OUT synch endpoint on the simulated device (design §8.3, behaviour §6): the class
tells it the nominal rate on that endpoint, whose handler runs with the record stream's own: while AHI records for a
record half, with the pair for a record-only pair."""
import pytest

from harness import uacset as u
from scenario.test_stream import steps

SYNCH_OUT = 0x11                # bmAttributes: isochronous, usage "feedback" (an explicit feedback or synch endpoint)
OPEN = 'open 0adc0000 48000'
ISO = -12


def capture_interface():
    """Interface 2: an adaptive capture on 0x82, its synch endpoint 0x02."""
    endpoints = [u.endpoint(0x82, u.ADAPTIVE_IN, 400), u.endpoint(0x02, SYNCH_OUT, 4)]
    return [u.interface(2, 0, 0, subclass=2), *u.streaming_alternate(2, 1, 6, 2, 2, 16, endpoints)]


def duplex(speed='high'):
    """A stereo function whose record half is the adaptive capture."""
    return u.text(u.stereo_function(capture=capture_interface()), speed=speed, replies=u.clock_replies(9, [48000]))


def recorder():
    """The adaptive capture alone: a record-only pair."""
    return u.text(u.stereo_function(playback=[], capture=capture_interface()), replies=u.clock_replies(9, [48000]))


def capture_side(log):
    """The RT-ISO operations on the capture's endpoints, in order."""
    return [w for w in steps(log) if w.startswith('iso') and w.endswith((' 82', ' 02'))]


@pytest.mark.scenario
@pytest.mark.covers('design §8.3 adaptive capture', 'design §9.6 the record half runs while AHI records')
def test_a_record_half_s_synch_endpoint_runs_with_its_data_endpoint_while_ahi_records(host):
    script = [OPEN, 'start play', 'start record', 'synch', 'stop record', 'stop play', 'close']
    results, log, _, _, released = host.pair(duplex(), script)
    assert [r[1] for r in results if r[0] == 'start'] == [0, 0]
    assert capture_side(log) == ['iso alloc 82', 'iso alloc 02', 'iso start 82', 'iso start 02', 'iso stop 02',
                                 'iso stop 82', 'iso free 02', 'iso free 82'], 'data first, then its synch'
    assert results[3] == ('synch', 4, 6 << 16), 'the nominal rate: 6 frames a microframe, 16.16 in 4 bytes'
    assert released['iso'] == 0


@pytest.mark.scenario
@pytest.mark.covers('design §8.3 adaptive capture', 'design §9.1 prefetch')
def test_the_synch_handler_is_fetched_ahead_by_the_latency_setting_in_its_packets(host):
    """16 ms of 4-byte packets every 125 us: a prefetch of its own, never 0, which the HCD would take literally."""
    _, log, _, _, _ = host.pair(recorder(), [OPEN])
    allocs = {r.endpoint: r.prefetch for r in log if r.kind == 'iso' and r.operation == 'alloc'}
    assert allocs[0x02] == 128 * 4


@pytest.mark.scenario
@pytest.mark.covers('design §8.3 adaptive capture', 'USB 2.0 §5.12.4.2')
def test_at_full_speed_the_synch_packet_is_10_14_in_three_bytes(host):
    results, _, _, _, _ = host.pair(duplex('full'), [OPEN, 'start both', 'synch'])
    assert results[2] == ('synch', 3, 48 << 14), '48 frames a 1 ms frame'


@pytest.mark.scenario
@pytest.mark.covers('design §8.3 adaptive capture', 'design §9.9 a record-only pair')
def test_a_record_only_pair_runs_its_synch_endpoint_while_it_runs(host):
    results, log, _, _, released = host.pair(recorder(), [OPEN, 'start 50 record', 'synch', 'stop record', 'close'])
    assert capture_side(log) == ['iso alloc 82', 'iso alloc 02', 'iso start 82', 'iso start 02', 'iso stop 02',
                                 'iso stop 82', 'iso free 02', 'iso free 82']
    assert results[2] == ('synch', 4, 6 << 16) and released['iso'] == 0


@pytest.mark.scenario
@pytest.mark.covers('design §8.3 adaptive capture', 'design §9.6')
def test_a_synch_endpoint_the_hcd_refuses_refuses_the_recording(host):
    script = [OPEN, 'start play', 'refuse 02', 'start record', 'stop both', 'close']
    results, log, _, _, released = host.pair(duplex(), script)
    assert results[3] == ('start', ISO, 0)
    assert capture_side(log)[2:5] == ['iso start 82', 'iso refused 02', 'iso stop 82'], 'its data endpoint stopped'
    assert released['iso'] == 0


@pytest.mark.scenario
@pytest.mark.covers('design §8.3 adaptive capture')
def test_a_capture_without_a_synch_endpoint_has_no_synch(host):
    results, log, _, _, _ = host.pair(u.text(u.stereo_function(), replies=u.clock_replies(9, [48000])),
                                      [OPEN, 'start both', 'synch'])
    assert results[2] == ('synch', 0, -1) and ' 02' not in ' '.join(capture_side(log))

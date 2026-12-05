"""The stream plan (design §8.1-8.4, §9.2): alternate, pacing, partner, geometry, buffers."""
import pathlib

import pytest

from harness import uacset as u

UMC = (pathlib.Path(__file__).resolve().parent.parent / 'fixtures' / 'umc204hd-fw1.12.uacset').read_text()


def function(playback=None, capture=None, speed='high', **options):
    return u.text(u.stereo_function(playback=playback, capture=capture), speed=speed, **options)


def alternates(number, specs, terminal=1, channels=2):
    """An interface with alternates of (subslot, bits, endpoints)."""
    parts = [u.interface(number, 0, 0, subclass=2)]
    for alternate, (subslot, bits, endpoints) in enumerate(specs, 1):
        parts += u.streaming_alternate(number, alternate, terminal, channels, subslot, bits, endpoints)
    return parts


@pytest.mark.unit
@pytest.mark.covers('design §8.2', 'design §8.3 explicit feedback', 'design §8.4')
def test_the_umc204hd_plays_16_bit_on_alternate_2_with_its_feedback_endpoint(host):
    plan = host.plan(UMC, 1, 48000)
    assert plan['alternate'] == 2 and plan['sync'] == 'explicit' and plan['bits'] == 16
    assert plan['ips'] == 8000 and plan['nominal'] == 6 << 16 and plan['bus'] == 6 << 16
    assert plan['frame'] == 8 and plan['maxframes'] == 25 and plan['lock'] == 8


@pytest.mark.unit
@pytest.mark.covers('design §8.2 HiFi takes the highest resolution')
def test_the_umc204hd_plays_hifi_on_alternate_1(host):
    plan = host.plan(UMC, 1, 192000, hifi=True)
    assert plan['alternate'] == 1 and plan['bits'] == 24 and plan['frame'] == 16 and plan['maxframes'] == 25


@pytest.mark.unit
@pytest.mark.covers('design §8.3 capture', 'design §9.6')
def test_the_umc204hd_records_on_interface_2(host):
    plan = host.plan(UMC, 2, 48000, pass_frames=960)
    assert plan['sync'] == 'capture' and plan['alternate'] == 1 and plan['frame'] == 8
    assert plan['ring'] == 2 * 960 * 8 + 2 * 1024 * 8 + 2 * 25 * 8


@pytest.mark.unit
@pytest.mark.covers('design §8.2 format')
def test_16_bit_modes_take_the_lowest_of_at_least_16_bits_and_hifi_the_highest(host):
    specs = [(4, 24, [u.endpoint(0x01, u.ADAPTIVE_OUT, 600)]), (2, 16, [u.endpoint(0x01, u.ADAPTIVE_OUT, 600)]),
             (1, 8, [u.endpoint(0x01, u.ADAPTIVE_OUT, 600)])]
    text = function(playback=alternates(1, specs))
    assert host.plan(text, 1, 48000)['alternate'] == 2
    assert host.plan(text, 1, 48000, hifi=True)['alternate'] == 1
    only_24 = function(playback=alternates(1, specs[:1]))
    assert host.plan(only_24, 1, 48000)['alternate'] == 1


@pytest.mark.unit
@pytest.mark.covers('design §8.2 ties', 'behaviour §5 choosing among equal alternates')
def test_ties_prefer_not_asynchronous_playback_then_the_larger_payload(host):
    specs = [(2, 16, [u.endpoint(0x01, u.ASYNC_OUT, 600), u.endpoint(0x81, u.FEEDBACK, 4)]),
             (2, 16, [u.endpoint(0x01, u.ADAPTIVE_OUT, 300)]), (2, 16, [u.endpoint(0x01, u.ADAPTIVE_OUT, 400)])]
    assert host.plan(function(playback=alternates(1, specs)), 1, 48000)['alternate'] == 3


@pytest.mark.unit
@pytest.mark.covers('design §8.2 ties', 'behaviour §5 choosing among equal alternates')
def test_ties_prefer_not_adaptive_capture(host):
    specs = [(2, 16, [u.endpoint(0x82, u.ADAPTIVE_IN, 400)]), (2, 16, [u.endpoint(0x82, u.SYNC_IN, 200)])]
    assert host.plan(function(capture=alternates(2, specs, terminal=6)), 2, 48000)['alternate'] == 2


@pytest.mark.unit
@pytest.mark.covers('design §8.2 bandwidth')
def test_a_rate_no_alternate_carries_gets_no_plan(host):
    specs = [(2, 16, [u.endpoint(0x01, u.ADAPTIVE_OUT, 32)])]
    text = function(playback=alternates(1, specs))
    assert host.plan(text, 1, 48000)['alternate'] == 1
    assert host.plan(text, 1, 96000) == {'error': 1}


@pytest.mark.unit
@pytest.mark.covers('design §7.4 payload', 'behaviour §5 packet sizes')
@pytest.mark.parametrize('interface, endpoint, carried', [
    (1, u.endpoint(0x01, u.ADAPTIVE_OUT, 24), True), (1, u.endpoint(0x01, u.SYNC_OUT, 24), True),
    (1, u.endpoint(0x01, u.ASYNC_OUT, 24), False), (1, u.endpoint(0x01, u.ASYNC_OUT, 28), True),
    (2, u.endpoint(0x82, u.ASYNC_IN, 24), True),
], ids=['adaptive', 'synchronous', 'asynchronous', 'asynchronous with room', 'capture'])
def test_only_playback_the_device_paces_needs_a_frame_above_the_nominal_count(host, interface, endpoint, carried):
    """48 kHz at 8,000 intervals a second is 6 stereo 16-bit frames, 24 bytes."""
    half = alternates(interface, [(2, 16, [endpoint])], terminal=1 if interface == 1 else 6)
    text = function(**{'playback' if interface == 1 else 'capture': half})
    assert (host.plan(text, interface, 48000) != {'error': 1}) == carried


@pytest.mark.unit
@pytest.mark.covers('design §8.4 service interval', 'behaviour §7')
@pytest.mark.parametrize('speed, interval, ips', [('full', 4, 1000), ('high', 1, 8000), ('high', 2, 4000),
                                                  ('high', 4, 1000)])
def test_the_service_interval_follows_speed_and_binterval(host, speed, interval, ips):
    specs = [(2, 16, [u.endpoint(0x01, u.ADAPTIVE_OUT, 600, interval)])]
    plan = host.plan(function(playback=alternates(1, specs), speed=speed), 1, 44100)
    assert plan['ips'] == ips and plan['nominal'] == host.nominal(44100, ips)


@pytest.mark.unit
@pytest.mark.covers('design §8.3', 'behaviour §6 sync type')
def test_adaptive_and_synchronous_playback_are_paced_at_nominal(host):
    for sync in (u.ADAPTIVE_OUT, u.SYNC_OUT):
        specs = [(2, 16, [u.endpoint(0x01, sync, 600)])]
        assert host.plan(function(playback=alternates(1, specs)), 1, 48000)['sync'] == 'nominal'


@pytest.mark.unit
@pytest.mark.covers('design §8.3 adaptive capture', 'behaviour §6 adaptive capture', 'USB 2.0 §5.12.4.2')
@pytest.mark.parametrize('speed, synch, length, packets', [('high', 6 << 16, 4, 128), ('full', 48 << 14, 3, 16)])
def test_adaptive_capture_with_a_synch_endpoint_is_told_the_nominal_rate(host, speed, synch, length, packets):
    """48 kHz is 6 frames a 125 us microframe, sent in 16.16 at high speed, and 48 a 1 ms frame, in 10.14 at full
    speed; the synch endpoint may be fetched ahead by the latency setting's 16 ms of its packets."""
    specs = [(2, 16, [u.endpoint(0x82, u.ADAPTIVE_IN, 400), u.endpoint(0x02, 0x11, 4)])]
    plan = host.plan(function(capture=alternates(2, specs, terminal=6), speed=speed), 2, 48000)
    assert plan['sync'] == 'adaptive' and (plan['synch'], plan['synchbytes']) == (synch, length), plan
    assert plan['prefetch'] == packets * length and plan['passes'] == 0


@pytest.mark.unit
@pytest.mark.covers('design §8.3 adaptive capture')
def test_adaptive_capture_without_a_synch_endpoint_is_a_plain_capture(host):
    specs = [(2, 16, [u.endpoint(0x82, u.ADAPTIVE_IN, 400)])]
    plan = host.plan(function(capture=alternates(2, specs, terminal=6)), 2, 48000)
    assert plan['sync'] == 'capture' and plan['synchbytes'] == 0 and plan['prefetch'] == 0


@pytest.mark.unit
@pytest.mark.covers('design §8.3 implicit', 'behaviour §6 generic rule')
def test_asynchronous_playback_without_feedback_is_paced_by_its_partner(host):
    play = alternates(1, [(2, 16, [u.endpoint(0x01, u.ASYNC_OUT, 600)])])
    partner = alternates(2, [(2, 16, [u.endpoint(0x82, u.IMPLICIT, 400)])], terminal=6)
    plan = host.plan(function(playback=play, capture=partner), 1, 48000)
    assert plan['sync'] == 'implicit' and plan['partner'] == 2


@pytest.mark.unit
@pytest.mark.covers('design §8.3 implicit', 'design §9.5 one count per interval')
def test_a_partner_at_another_service_interval_is_no_partner(host):
    """The OUT hook sends one of the partner's intervals per interval of its own (design §9.5): a capture endpoint
    every 1 ms can't pace a playback every 125 us, which would send an eighth of its frames."""
    play = alternates(1, [(2, 16, [u.endpoint(0x01, u.ASYNC_OUT, 600)])])
    partner = alternates(2, [(2, 16, [u.endpoint(0x82, u.IMPLICIT, 400, interval=4)])], terminal=6)
    plan = host.plan(function(playback=play, capture=partner), 1, 48000)
    assert plan['sync'] == 'nominal' and plan['partner'] == -1, plan


@pytest.mark.unit
@pytest.mark.covers('design §8.3 implicit', 'behaviour §6 generic rule')
def test_a_partner_the_class_can_t_stream_is_no_partner(host):
    """The engine counts the partner's frames by its format, and a shared record half records from it: an IN
    alternate in IEEE float (not PCM, so unusable) paces nothing."""
    play = alternates(1, [(2, 16, [u.endpoint(0x01, u.ASYNC_OUT, 600)])])
    partner = [u.interface(2, 0, 0, subclass=2),
               *u.streaming_alternate(2, 1, 6, 2, 4, 32, [u.endpoint(0x82, u.IMPLICIT, 400)], formats=0x04)]
    plan = host.plan(function(playback=play, capture=partner), 1, 48000)
    assert plan['sync'] == 'nominal' and plan['partner'] == -1, plan


@pytest.mark.unit
@pytest.mark.covers('design §8.3 no partner')
def test_asynchronous_playback_without_feedback_or_partner_is_paced_at_nominal(host):
    play = alternates(1, [(2, 16, [u.endpoint(0x01, u.ASYNC_OUT, 600)])])
    assert host.plan(function(playback=play), 1, 48000)['sync'] == 'nominal'


@pytest.mark.unit
@pytest.mark.covers('UACQ_PARTNER_SEARCH', 'behaviour §6 partner search')
def test_the_partner_search_finds_an_asynchronous_capture_next_door(host):
    play = alternates(1, [(2, 16, [u.endpoint(0x01, u.ASYNC_OUT, 600)])])
    plan = host.plan(function(playback=play, vendor=0x0499, product=0x1506), 1, 48000)
    assert plan['sync'] == 'implicit' and plan['partner'] == 2


@pytest.mark.unit
@pytest.mark.covers('design §9.2 ring', 'design §14.1 latency')
@pytest.mark.parametrize('latency, passes, ms', [(1, 1, 8), (2, 2, 16), (3, 3, 32)])
def test_latency_sets_the_low_water_passes_the_prefetch_and_so_the_ring(host, latency, passes, ms):
    """Below the ring's limit the low water at the longest pass, a pass more and a span to spare; above it what the
    HCD may still be sending, the prefetch and a span."""
    plan = host.plan(UMC, 1, 48000, latency=latency, pass_frames=960)
    span = 25 * 8
    nominal = 6 * 8                 # the prefetch is time at the nominal rate: 6 frames an interval at 48 kHz
    assert plan['span'] == span and plan['passes'] == passes
    assert plan['prefetch'] == ms * 8 * nominal
    assert plan['ring'] == (passes + 1) * 960 * 8 + span + plan['prefetch'] + span


@pytest.mark.unit
@pytest.mark.covers('design §9.2 prefill for the lock delay', 'ADC 2.0 §4.10.1.2')
def test_a_lock_delay_in_ms_becomes_frames(host):
    cs = u.cs_endpoint(lock_units=1, lock_delay=3)
    play = [u.interface(1, 0, 0, subclass=2),
            *u.streaming_alternate(1, 1, 1, 2, 2, 16, [u.endpoint(0x01, u.ADAPTIVE_OUT, 600)], cs=cs)]
    assert host.plan(function(playback=play), 1, 48000)['lock'] == 144


@pytest.mark.unit
@pytest.mark.covers('design §9.2 prefill for the lock delay', 'ADC 2.0 §4.10.1.2')
@pytest.mark.parametrize('delay, frames', [(100, 4410), (3, 133), (65535, 2890094)])
def test_a_lock_delay_in_ms_counts_every_frame_and_rounds_up(host, delay, frames):
    """44.1 frames a ms: 100 ms is 4410 frames, not 44 x 100; 3 ms is 132.3, so 133 cover the lock; the longest
    delay at 44.1 kHz needs no more than 32 bits on the way."""
    cs = u.cs_endpoint(lock_units=1, lock_delay=delay)
    play = [u.interface(1, 0, 0, subclass=2),
            *u.streaming_alternate(1, 1, 1, 2, 2, 16, [u.endpoint(0x01, u.ADAPTIVE_OUT, 600)], cs=cs)]
    assert host.plan(function(playback=play), 1, 44100)['lock'] == frames

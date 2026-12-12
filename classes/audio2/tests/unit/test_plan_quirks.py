"""The plan's quirk-driven rules (design §8.3, §13.2), the kind table's guard, the settings' edges."""
import struct

import pytest

from harness import uacset as u

PARTNER_SEARCH, PREFER_IMPLICIT, NEVER_IMPLICIT = 1 << 8, 1 << 9, 1 << 10


@pytest.fixture
def forced(host):
    """Force quirk bits for one test; cleared after it."""
    yield host.force
    host.force(0, 0)


def alternates(number, endpoints, terminal):
    return [u.interface(number, 0, 0, subclass=2),
            *u.streaming_alternate(number, 1, terminal, 2, 2, 16, endpoints)]


def function(play_endpoints, capture_endpoints, play_number=1, capture_number=2, **options):
    play = alternates(play_number, play_endpoints, 1)
    capture = alternates(capture_number, capture_endpoints, 6)
    interfaces = max(play_number, capture_number) + 1
    return u.text(u.stereo_function(playback=play, capture=capture, interfaces=interfaces), **options)


ASYNC_PLAY = [u.endpoint(0x01, u.ASYNC_OUT, 600)]
WITH_FEEDBACK = [u.endpoint(0x01, u.ASYNC_OUT, 600), u.endpoint(0x81, u.FEEDBACK, 4)]
ASYNC_CAPTURE = [u.endpoint(0x82, u.ASYNC_IN, 400)]
IMPLICIT_CAPTURE = [u.endpoint(0x82, u.IMPLICIT, 400)]


@pytest.mark.unit
@pytest.mark.covers('UACQ_PREFER_IMPLICIT', 'design §8.3')
def test_prefer_implicit_paces_from_the_partner_even_with_a_feedback_endpoint(host, forced):
    text = function(WITH_FEEDBACK, ASYNC_CAPTURE)
    assert host.plan(text, 1, 48000)['sync'] == 'explicit'
    forced(PREFER_IMPLICIT, 0)
    plan = host.plan(text, 1, 48000)
    assert plan['sync'] == 'implicit' and plan['partner'] == 2


@pytest.mark.unit
@pytest.mark.covers('UACQ_PREFER_IMPLICIT', 'design §8.3 no partner: the feedback endpoint after all')
def test_prefer_implicit_without_a_partner_falls_back_to_the_feedback_endpoint(host, forced):
    forced(PREFER_IMPLICIT, 0)
    assert host.plan(function(WITH_FEEDBACK, [u.endpoint(0x82, u.SYNC_IN, 400)]), 1, 48000)['sync'] == 'explicit'


@pytest.mark.unit
@pytest.mark.covers('UACQ_NEVER_IMPLICIT', 'behaviour §6 DIYINHK')
def test_never_implicit_turns_the_generic_rule_off(host, forced):
    text = function(ASYNC_PLAY, IMPLICIT_CAPTURE)
    assert host.plan(text, 1, 48000)['sync'] == 'implicit'
    forced(NEVER_IMPLICIT, 0)
    assert host.plan(text, 1, 48000)['sync'] == 'nominal'


@pytest.mark.unit
@pytest.mark.covers('UACQ_PARTNER_SEARCH', 'behaviour §6 partner search: interface - 1')
def test_the_partner_search_also_looks_one_interface_down(host, forced):
    forced(PARTNER_SEARCH, 0)
    plan = host.plan(function(ASYNC_PLAY, ASYNC_CAPTURE, play_number=2, capture_number=1), 2, 48000)
    assert plan['sync'] == 'implicit' and plan['partner'] == 1


@pytest.mark.unit
@pytest.mark.covers('design §13.2 implicit partner', 'behaviour §6 known devices')
def test_a_fixed_partner_from_the_quirk_table_is_taken_first(host):
    text = function(ASYNC_PLAY, [u.endpoint(0x81, u.ASYNC_IN, 400)], capture_number=3, vendor=0x0763,
                    product=0x2030)
    plan = host.plan(text, 1, 48000)
    assert plan['sync'] == 'implicit' and plan['partner'] == 3
    other = function(ASYNC_PLAY, [u.endpoint(0x85, u.ASYNC_IN, 400)], capture_number=3, vendor=0x0763,
                     product=0x2030)
    assert host.plan(other, 1, 48000)['sync'] == 'nominal'


@pytest.mark.unit
@pytest.mark.covers('design §8.3 partner checks')
def test_a_partner_must_be_isochronous_in(host, forced):
    forced(PARTNER_SEARCH, 0)
    bulk_in = function(ASYNC_PLAY, [u.endpoint(0x82, 0x02, 64)])
    assert host.plan(bulk_in, 1, 48000)['sync'] == 'nominal'


@pytest.mark.unit
@pytest.mark.covers('design §14.1 latency default')
def test_a_latency_out_of_range_is_the_default(host):
    text = u.text(u.stereo_function())
    assert host.plan(text, 1, 48000, latency=9)['passes'] == host.plan(text, 1, 48000, latency=2)['passes'] == 2


@pytest.mark.unit
@pytest.mark.covers('design §7.4 rate limits', 'behaviour §5 Presonus')
def test_rate_limits_keep_an_alternate_from_other_rates(host):
    play = [u.interface(1, 0, 0, subclass=2)]
    for number in (1, 2):
        play += u.streaming_alternate(1, number, 1, 2, 2, 16, [u.endpoint(0x01, u.ADAPTIVE_OUT, 600)])
    text = u.text(u.stereo_function(playback=play), vendor=0x194f, product=0x010c)
    assert host.plan(text, 1, 48000)['alternate'] == 1
    assert host.plan(text, 1, 96000)['alternate'] == 2
    assert host.plan(text, 1, 192000) == {'error': 1}


@pytest.mark.unit
@pytest.mark.covers('design §17.2 pattern 13 kinds')
def test_a_kind_past_the_last_reads_as_none(host):
    assert host.kind_name(2) == 'volume' and host.kind_name(250) == 'none'


@pytest.mark.unit
@pytest.mark.covers('design §14.2 UA2V')
def test_a_values_chunk_without_a_whole_record_size_reads_nothing(host):
    values = 0x55413256                         # 'UA2V'
    assert host.values_read(struct.pack('=II', values, 1) + b'\0') == []
    assert host.values_read(struct.pack('=II', values, 0)) == []

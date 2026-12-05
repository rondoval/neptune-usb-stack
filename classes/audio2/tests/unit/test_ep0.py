"""The paced EP0 policy (design §5.1) on the simulated device: pauses, retries, SET_INTERFACE's backoff."""
import pytest

from harness import uacset as u
from harness.bindreport import requests

SET = u.text(u.stereo_function())
GET_FREQUENCY = 'get a1 01 0100 0900 4'
STALL, TIMEOUT, OFFLINE, NAK_TIMEOUT, TRANSACTION = 4, 6, 1, 10, 15


def run(host, script, scenario=None, **policy):
    """Run a script: (results as (error, actual), the request log, the counters' text)."""
    report = host.ep0(SET, '\n'.join(script), scenario, **policy)
    results = [tuple(int(v) for v in line.split()) for line in report['results'].splitlines()]
    return results, requests(report['requests']), report['counters']


def counter(text, name):
    words = text.split()
    return int(words[words.index(name) + 1])


@pytest.mark.unit
@pytest.mark.covers('design §5.1', 'behaviour §3 pacing')
def test_the_pause_follows_every_request_failed_or_not(host):
    results, log, _ = run(host, [GET_FREQUENCY, GET_FREQUENCY], 'get 01 0100 0900 1 !4\nget 01 0100 0900 * 80 bb 00 00',
                          request_pause=20)
    assert [r[0] for r in results] == [STALL, 0]
    assert [(r.time, r.kind) for r in log] == [(0, 'get'), (0, 'delay'), (20, 'get'), (20, 'delay')]
    assert all(r.milliseconds == 20 for r in log if r.kind == 'delay')


@pytest.mark.unit
@pytest.mark.covers('design §5.1')
def test_no_pause_is_taken_when_the_policy_has_none(host):
    _, log, _ = run(host, [GET_FREQUENCY, GET_FREQUENCY])
    assert [r.kind for r in log] == ['get', 'get']


@pytest.mark.unit
@pytest.mark.covers('design §5.1', 'behaviour §3 errors')
def test_a_failed_request_is_sent_again_up_to_the_retries(host):
    results, log, counters = run(host, [GET_FREQUENCY], 'get 01 0100 0900 2 !4\nget 01 0100 0900 * 80 bb 00 00',
                                 retries=3)
    assert results == [(0, 4)]
    assert [r.kind for r in log] == ['get', 'get', 'get']
    assert counter(counters, 'retries') == 2 and counter(counters, 'failed') == 0


@pytest.mark.unit
@pytest.mark.covers('design §5.1', 'behaviour §3 errors')
def test_a_request_that_keeps_failing_ends_after_its_retries(host):
    results, log, counters = run(host, [GET_FREQUENCY], 'get 01 0100 0900 * !4', retries=2)
    assert results == [(STALL, 0)]
    assert len(log) == 3
    assert counter(counters, 'failed') == 1


@pytest.mark.unit
@pytest.mark.covers('design §5.1', 'behaviour §3 errors')
@pytest.mark.parametrize('error', [TIMEOUT, NAK_TIMEOUT, OFFLINE], ids=['timeout', 'NAK timeout', 'offline'])
def test_a_timeout_or_a_device_gone_is_never_retried(host, error):
    results, log, counters = run(host, [GET_FREQUENCY], f'get 01 0100 0900 * !{error}', retries=5)
    assert results == [(error, 0)]
    assert len(log) == 1
    assert counter(counters, 'retries') == 0
    assert counter(counters, 'timeouts') == (0 if error == OFFLINE else 1)


@pytest.mark.unit
@pytest.mark.covers('design §5.1', 'behaviour §8 SET_INTERFACE')
def test_set_interface_after_a_transaction_error_backs_off_and_succeeds(host):
    results, log, counters = run(host, ['interface 1 1'], f'interface 1 2 !{TRANSACTION}', interface_pause=50)
    assert results == [(0, 0)]
    assert [(r.time, r.kind, getattr(r, 'milliseconds', None)) for r in log] == [
        (0, 'interface', None), (0, 'delay', 5), (5, 'interface', None), (5, 'delay', 10),
        (15, 'interface', None), (15, 'delay', 50)]
    assert counter(counters, 'interface') == 3


@pytest.mark.unit
@pytest.mark.covers('design §5.1', 'behaviour §8 SET_INTERFACE')
def test_set_interface_gives_up_after_five_retries(host):
    results, log, _ = run(host, ['interface 1 1'], f'interface 1 * !{TRANSACTION}')
    assert results == [(TRANSACTION, 0)]
    assert [r.milliseconds for r in log if r.kind == 'delay'] == [5, 10, 20, 40, 80]
    assert sum(r.kind == 'interface' for r in log) == 6


@pytest.mark.unit
@pytest.mark.covers('design §5.1', 'behaviour §8 SET_INTERFACE')
def test_set_interface_refused_by_a_stall_is_not_sent_again(host):
    results, log, _ = run(host, ['interface 1 1'], f'interface 1 * !{STALL}', interface_pause=50)
    assert results == [(STALL, 0)]
    assert [r.kind for r in log] == ['interface', 'delay']
    assert log[1].milliseconds == 50


@pytest.mark.unit
@pytest.mark.covers('design §5.1')
def test_a_script_line_that_does_not_read_is_refused(host):
    from harness.host import HostError
    with pytest.raises(HostError):
        host.ep0(SET, 'nonsense')


ONCE, WHOLE = 1, 2                         # CLS_EP0F_*
RUNT = 9


@pytest.mark.unit
@pytest.mark.covers('design §5.1', 'behaviour §3 retries')
def test_a_request_sent_once_is_not_sent_again(host):
    results, log, counters = run(host, [f'{GET_FREQUENCY} {ONCE:x}'], 'get 01 0100 0900 * !4', retries=5)
    assert results == [(STALL, 0)]
    assert len(log) == 1
    assert counter(counters, 'retries') == 0 and counter(counters, 'failed') == 1


@pytest.mark.unit
@pytest.mark.covers('design §5.1', 'behaviour §3 short replies')
def test_a_short_answer_that_had_to_be_whole_is_a_failed_attempt(host):
    results, log, counters = run(host, [f'{GET_FREQUENCY} {WHOLE:x}'],
                                 'get 01 0100 0900 2 80 bb\nget 01 0100 0900 * 80 bb 00 00', retries=5)
    assert results == [(0, 4)]
    assert len(log) == 3
    assert counter(counters, 'retries') == 2


@pytest.mark.unit
@pytest.mark.covers('design §5.1', 'behaviour §3 short replies')
def test_a_short_answer_that_never_comes_whole_fails(host):
    results, log, _ = run(host, [f'{GET_FREQUENCY} {WHOLE:x}', GET_FREQUENCY], 'get 01 0100 0900 * 80 bb', retries=2)
    assert results == [(RUNT, 0), (0, 2)]
    assert len(log) == 4

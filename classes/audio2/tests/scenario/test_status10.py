"""1.0 status words (design §12.4, behaviour §11): each word of a transfer is served and answered with Get Status.
Its entity's rows that AHI or the class owns are read at once; the others are marked not read, and read again when
a window lists them."""
import pytest

from harness import uacset10 as v

STATUS_ENDPOINT = 0x83
SET = v.text(v.headset_function(status=STATUS_ENDPOINT), replies=v.HEADSET_REPLIES)
GET_STAT, GET_CUR = 0xff, 0x81
FROM_CONTROL, FROM_STREAMING, FROM_ENDPOINT, MEMORY, PENDING = 0x00, 0x01, 0x02, 0x40, 0x80
PLAYBACK_UNIT, CAPTURE_UNIT, USER_UNIT = 2, 5, 7
# a feature unit off every path: its rows are the user's, read when the Controls page lists them
USER_SET = v.text(v.headset_function(status=STATUS_ENDPOINT, extra_ac=[v.feature_unit(USER_UNIT, 1, [0x03, 0, 0])]),
                  replies=v.HEADSET_REPLIES + v.feature_replies(USER_UNIT))
MUTE, VOLUME = 0x0100, 0x0200
STALL = 4
# the simulated device stalls what no rule or reply answers: these answer Get Status with the null packet the
# specification expects
NULL_PACKETS = '\n'.join(f'get ff 0000 {index:04x} *' for index in (0x0000, 0x0001, 0x0082, 0x0200, 0x0500, 0x4d00))


def counts(dump):
    """The status line of the states section, as {word: number}."""
    line = next(item for item in dump.items('states') if item.startswith('status'))
    words = line.split()[1:]
    return {words[i]: words[i + 1] for i in range(0, len(words) - 1, 2)}


def answers(log):
    return [(request.type, request.value, request.index, request.length, request.result)
            for request in log if request.kind == 'get' and request.request == GET_STAT]


@pytest.mark.scenario
@pytest.mark.covers('design §12.4', 'behaviour §11 the 1.0 status word', 'ADC 1.0 §3.7.1.2')
def test_a_status_word_is_answered_with_get_status_and_goes_to_the_control_service(host):
    report = host.bind(SET, messages=[bytes([PENDING | FROM_CONTROL, PLAYBACK_UNIT])], scenario=NULL_PACKETS)
    found = counts(report.dump)
    assert (found['messages'], found['dropped'], found['control']) == ('1', '0', '1')
    assert (found['answers'], found['refused']) == ('1', '0')
    assert answers(report.requests) == [(0xa1, 0, PLAYBACK_UNIT << 8, 2, '0')]
    assert report.clean()


@pytest.mark.scenario
@pytest.mark.covers('design §12.4', 'behaviour §11 the 1.0 status word')
def test_a_transfer_brings_a_word_for_every_two_bytes_and_an_odd_byte_is_dropped(host):
    transfer = bytes([FROM_CONTROL, PLAYBACK_UNIT, FROM_CONTROL, CAPTURE_UNIT, FROM_CONTROL])
    report = host.bind(SET, messages=[transfer, bytes([FROM_CONTROL])], scenario=NULL_PACKETS)
    found = counts(report.dump)
    assert (found['messages'], found['control'], found['answers']) == ('2', '2', '2')
    assert [answer[2] for answer in answers(report.requests)] == [PLAYBACK_UNIT << 8, CAPTURE_UNIT << 8]


@pytest.mark.scenario
@pytest.mark.covers('design §12.4', 'ADC 1.0 §5.2.4.2')
@pytest.mark.parametrize('word, answer', [((FROM_STREAMING, 1), (0xa1, 0, 0x0001, 2, '0')),
                                          ((FROM_ENDPOINT, 0x82), (0xa2, 0, 0x0082, 2, '0')),
                                          ((FROM_CONTROL, 0), (0xa1, 0, 0x0000, 2, '0')),
                                          ((FROM_CONTROL, 77), (0xa1, 0, 77 << 8, 2, '0'))],
                         ids=['a streaming interface', 'an endpoint', 'the interface itself', 'no such entity'])
def test_a_word_the_class_drops_is_still_answered(host, word, answer):
    report = host.bind(SET, messages=[bytes(word)], scenario=NULL_PACKETS)
    found = counts(report.dump)
    assert (found['messages'], found['dropped'], found['answers'], found['refused']) == ('1', '1', '1', '0')
    assert answers(report.requests) == [answer]


@pytest.mark.scenario
@pytest.mark.covers('design §12.4', 'behaviour §11 memory changes')
@pytest.mark.parametrize('word', [(MEMORY, PLAYBACK_UNIT), (0x03, PLAYBACK_UNIT)],
                         ids=['memory changed', 'an originator type not defined'])
def test_a_word_that_asks_for_no_get_status_is_dropped_unanswered(host, word):
    report = host.bind(SET, messages=[bytes(word)])
    found = counts(report.dump)
    assert (found['messages'], found['dropped']) == ('1', '1')
    assert 'answers' not in found
    assert answers(report.requests) == []


@pytest.mark.scenario
@pytest.mark.covers('design §12.4', 'behaviour §11 devices without get status')
def test_a_refused_answer_is_counted_sent_once_and_the_word_is_served(host):
    report = host.bind(SET, messages=[bytes([FROM_CONTROL, PLAYBACK_UNIT])], scenario='get ff 0000 0200 * !4')
    found = counts(report.dump)
    assert (found['control'], found['answers'], found['refused']) == ('1', '1', '1')
    assert len(answers(report.requests)) == 1


def reads(log, unit):
    return [request.value for request in log
            if request.kind == 'get' and request.request == GET_CUR and request.index == unit << 8]


def word(unit):
    return f'm {FROM_CONTROL:02x} {unit:02x}'


@pytest.mark.scenario
@pytest.mark.covers('design §12.4 rows not read', 'design §12.1')
def test_a_word_reads_ahi_s_rows_at_once(host):
    _, log, _, _, _ = host.pair(SET, [word(PLAYBACK_UNIT)])
    assert reads(log, PLAYBACK_UNIT) == [MUTE, VOLUME]
    assert reads(log, CAPTURE_UNIT) == []


@pytest.mark.scenario
@pytest.mark.covers('design §12.4 rows not read', 'design §10.5 resume')
def test_a_resume_after_a_word_still_writes_ahi_s_rows_back(host):
    _, log, _, _, _ = host.pair(SET, [word(PLAYBACK_UNIT), 'resume'])
    written = [(request.value, request.index) for request in log if request.kind == 'set']
    assert (MUTE, PLAYBACK_UNIT << 8) in written and (VOLUME, PLAYBACK_UNIT << 8) in written


@pytest.mark.scenario
@pytest.mark.covers('design §12.4 rows not read', 'design §12.1')
def test_a_word_reads_none_of_the_user_s_rows_until_a_window_lists_them(host):
    _, first, _, _, _ = host.pair(USER_SET, ['list 0 64'])
    _, marked, _, _, _ = host.pair(USER_SET, ['list 0 64', word(USER_UNIT)])
    _, listed, _, _, _ = host.pair(USER_SET, ['list 0 64', word(USER_UNIT), 'list 0 64'])
    assert reads(first, USER_UNIT) == [MUTE, VOLUME], 'the first listing reads the rows'
    assert reads(marked, USER_UNIT) == [MUTE, VOLUME], 'the word reads none'
    assert reads(listed, USER_UNIT) == [MUTE, VOLUME] * 2, 'the next listing reads them again'


@pytest.mark.scenario
@pytest.mark.covers('design §12.4 rows not read')
def test_a_repeated_word_costs_one_answer_each_and_no_more_reads(host):
    _, once, _, _, _ = host.pair(USER_SET, ['list 0 64', word(USER_UNIT), 'list 0 64'])
    _, thrice, _, _, _ = host.pair(USER_SET, ['list 0 64'] + [word(USER_UNIT)] * 3 + ['list 0 64'])
    assert reads(thrice, USER_UNIT) == reads(once, USER_UNIT)
    assert len(answers(thrice)) == 3


@pytest.mark.scenario
@pytest.mark.covers('design §12.4 rows not read', 'design §12.1')
def test_a_row_whose_read_failed_is_not_asked_again_for_a_word(host):
    refused = f'get 81 {MUTE:04x} {USER_UNIT << 8:04x} * !{STALL}'
    _, once, _, _, _ = host.pair(USER_SET, ['list 0 64', 'list 0 64'], scenario=refused)
    _, after, _, _, _ = host.pair(USER_SET, ['list 0 64', word(USER_UNIT), 'list 0 64'], scenario=refused)
    assert reads(once, USER_UNIT).count(MUTE) > 0
    assert reads(after, USER_UNIT).count(MUTE) == reads(once, USER_UNIT).count(MUTE)
    assert reads(after, USER_UNIT).count(VOLUME) == 2


@pytest.mark.scenario
@pytest.mark.covers('design §12.4 rows not read', 'design §14.7 the window waits')
def test_a_word_wakes_a_waiting_window_once(host):
    _, _, dump, _, _ = host.pair(USER_SET, ['list 0 64'])
    _, _, marked, _, _ = host.pair(USER_SET, ['list 0 64', word(USER_UNIT)])
    _, _, again, _, _ = host.pair(USER_SET, ['list 0 64', word(USER_UNIT), word(USER_UNIT)])
    def flags(found, unit):
        return {key: row['flags'] for key, row in found.cached().items() if key[0] == unit}
    assert flags(marked, USER_UNIT) != flags(dump, USER_UNIT)
    assert flags(marked, PLAYBACK_UNIT) == flags(dump, PLAYBACK_UNIT)
    assert flags(again, USER_UNIT) == flags(marked, USER_UNIT)

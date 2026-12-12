"""Suspend and resume on the simulated device (design §10.5, behaviour §14): suspend is refused while a program holds
a mode, and always with the quirk "no suspend"; a resume writes the control cache back, the channels first and the
masters last, AHI's and the user's values only; a dying binding writes nothing."""
import pytest

from scenario.test_controls import TRIM, words
from scenario.test_stream import UMC
from scenario.test_unplug import answers

OPEN = 'open 0adc0000 48000'
NO_SUSPEND = 1 << 18
PLAYBACK, CAPTURE = 0x0a00, 0x0b00          # wIndex: the UMC204HD's feature units 10 and 11 on interface 0
MUTE, VOLUME = 0x0100, 0x0200               # wValue: the control, channel 0


@pytest.fixture
def forced(host):
    yield host.force
    host.force(0, 0)


def sets(log):
    return [words(request)[1:] for request in log if request.kind == 'set']


@pytest.mark.scenario
@pytest.mark.covers('design §10.5 suspend', 'arch §2 no suspend while a stream runs')
def test_suspend_is_refused_while_a_program_holds_a_mode(host):
    results, _, _, _, _ = host.pair(UMC, ['suspend', OPEN, 'suspend', 'start 50 play', 'suspend', 'close', 'suspend'])
    assert answers(results, 'suspend') == [1, 0, 0, 1], results


@pytest.mark.scenario
@pytest.mark.covers('design §10.5 suspend', 'behaviour §14 never suspend while bound', 'UACQ_NO_SUSPEND')
def test_the_quirk_no_suspend_refuses_always(host, forced):
    forced(NO_SUSPEND, 0)
    results, _, _, _, _ = host.pair(UMC, ['suspend'])
    assert answers(results, 'suspend') == [0]


@pytest.mark.scenario
@pytest.mark.covers('design §10.5 resume', 'arch §7.6')
def test_a_resume_writes_back_ahi_s_and_the_user_s_values_channels_first_masters_last(host):
    _, log, _, _, _ = host.pair(UMC, [f'ctrlset {TRIM} -512', 'resume'])
    written = sets(log)
    assert written[0] == (0x0201, PLAYBACK), 'the trim the user set'
    assert written[1:] == [(0x0201, PLAYBACK), (MUTE, PLAYBACK), (VOLUME, PLAYBACK), (MUTE, CAPTURE),
                           (VOLUME, CAPTURE)], written


@pytest.mark.scenario
@pytest.mark.covers('design §10.5 resume', 'design §10.4')
def test_a_dying_binding_writes_nothing_at_a_resume(host):
    _, log, _, _, _ = host.pair(UMC, ['release', 'resume'])
    assert sets(log) == []

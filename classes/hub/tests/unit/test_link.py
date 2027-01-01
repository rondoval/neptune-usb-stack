"""How hubss.usbclass recovers a port whose SuperSpeed link failed (nFollowLink(), nRecoverLink()): a few warm
resets, then it leaves the port alone until a link works there again. The port is the link runner's
(host/link/link.c): its link fails again after each reset until the script mends it."""
import pytest

from harness.ports import C_PORT_CONNECTION, OK, WARN, logged

pytestmark = pytest.mark.link

# the class's LINK_RESET_TRIES
TRIES = 5

# wPortChange's link state change and configuration error
C_LINK_STATE = 0x0040
C_CONFIG_ERROR = 0x0080

# wPortStatus, powered: SS.Inactive without a device seen (a Raspberry Pi 5's port with a USB 3 hub that did not
# link, 2027-01-01) and with one, Compliance, an empty port, and a device whose link is in U0
INACTIVE = 0x02c0
INACTIVE_CONNECTED = 0x02c1
COMPLIANCE = 0x0340
EMPTY = 0x02a0
WORKING = 0x0203

FAILURES = [pytest.param(INACTIVE, C_LINK_STATE, id='inactive'),
            pytest.param(INACTIVE_CONNECTED, C_LINK_STATE | C_PORT_CONNECTION, id='inactive-connected'),
            pytest.param(COMPLIANCE, C_LINK_STATE, id='compliance'),
            pytest.param(EMPTY, C_CONFIG_ERROR, id='config-error')]


def broken(status, change):
    """The script line of a port whose link keeps failing this way."""
    return f'broken {status:04x} {change:04x}'


def report(status, change):
    """The script line of a port that is now like this, which the hub reports."""
    return f'report {status:04x} {change:04x}'


def hints(out):
    """The log lines that say the class gave the port up."""
    return [(level, port) for level, port, text in logged(out) if 'giving up' in text and 'cable' in text]


@pytest.mark.parametrize('status, change', FAILURES)
def test_a_link_that_keeps_failing_is_given_up(link, status, change):
    """Each reset makes the link fail anew and the hub report it: after a few the class stops, and says so
    once."""
    out = link.run([broken(status, change), report(status, change)])
    assert out.count('warm-reset') == TRIES
    assert hints(out) == [(WARN, 1)]
    assert out[-1] == 'quiet'


def test_a_port_given_up_stays_so_without_another_line(link):
    """Further failures of a port given up, as without a new link in between, cause no reset and no line."""
    again = report(INACTIVE, C_LINK_STATE)
    out = link.run([broken(INACTIVE, C_LINK_STATE), again, again, again])
    assert out.count('warm-reset') == TRIES
    assert len(hints(out)) == 1


def test_a_link_that_drops_by_itself_is_not_a_new_connection(link):
    """A disconnect alone gives no new resets: a link that keeps failing may drop and come back."""
    failure = report(INACTIVE, C_LINK_STATE)
    out = link.run([broken(INACTIVE, C_LINK_STATE), failure, report(EMPTY, C_PORT_CONNECTION), failure])
    assert out.count('warm-reset') == TRIES


@pytest.mark.parametrize('resets', [1, 2, TRIES])
def test_a_link_that_a_reset_mends_recovers(link, resets):
    """The old device goes, the link comes up, and the device is set up again; nothing is given up."""
    out = link.run(['device', broken(INACTIVE, C_LINK_STATE), f'mend {resets}', report(INACTIVE, C_LINK_STATE)])
    assert out.count('warm-reset') == resets
    assert out.count('device freed') == 1 and out.count('device set up') == 1
    assert logged(out)[-1][:2] == (OK, 1)
    assert out[-1] == 'quiet'


def test_a_device_set_up_again_gives_all_resets_back(link):
    """Failures far apart, each mended by the last reset allowed, do not add up."""
    failure = [f'mend {TRIES}', report(INACTIVE, C_LINK_STATE)]
    out = link.run([broken(INACTIVE, C_LINK_STATE), *failure, *failure, *failure])
    assert out.count('device set up') == 3
    assert hints(out) == []


@pytest.mark.parametrize('change', [C_PORT_CONNECTION, C_LINK_STATE])
def test_a_given_up_port_starts_again_with_a_link_that_works(link, change):
    """After a new connection, or a link that came to U0, a failure gets its resets again."""
    failure = report(INACTIVE, C_LINK_STATE)
    out = link.run([broken(INACTIVE, C_LINK_STATE), failure, report(WORKING, change), failure])
    assert out.count('warm-reset') == 2 * TRIES
    assert hints(out) == [(WARN, 1)] * 2

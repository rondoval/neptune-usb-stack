"""A picture size the bus has no room for: the stream starts in the largest smaller mode that fits.

usbvideo.device says UVERR_NOBANDWIDTH at NSCMD_UV_SETMODE when the camera's endpoint cannot carry the mode,
and at CMD_START when the host controller has no room for it beside the other devices. The script's
"nobandwidth setmode|start <pixels>" makes either refuse every mode of that many pixels or more. A mode is
"<format> <width>x<height> ok|nobandwidth"; VHI_ERR_COULD_NOT_INIT is 2.
"""
import textwrap

import pytest

pytestmark = pytest.mark.unit

# A webcam's JPEG modes, its default first
WEBCAM = '''
    mode MJPG 640 480 default
    mode MJPG 320 240
    mode MJPG 160 120
'''


def script(*parts):
    """A runner script from blocks of lines, the handle opened first and closed last."""
    return 'open\n' + ''.join(textwrap.dedent(part).strip() + '\n' for part in parts) + 'close\n'


def kinds(result):
    """The kind of each picture: "jpeg", "yuv" or "none"."""
    return [picture.split()[0] for picture in result.pictures()]


def test_a_mode_the_endpoint_cannot_carry_gives_the_next_smaller_picture(video):
    """NSCMD_UV_SETMODE refuses 640 x 480: the picture comes in 320 x 240."""
    result = video.run(script(WEBCAM, 'nobandwidth setmode 100000\ndigitize 640 480'))
    assert result.modes_tried() == ['MJPG 640x480 nobandwidth', 'MJPG 320x240 ok']
    assert result.starts() == ['ok']
    assert kinds(result) == ['jpeg']


def test_a_mode_the_controller_has_no_room_for_gives_the_next_smaller_picture(video):
    """CMD_START refuses 640 x 480: the mode is set again to 320 x 240, and the stream starts in that."""
    result = video.run(script(WEBCAM, 'nobandwidth start 100000\ndigitize 640 480'))
    assert result.modes_tried() == ['MJPG 640x480 ok', 'MJPG 320x240 ok']
    assert result.starts() == ['nobandwidth', 'ok']
    assert kinds(result) == ['jpeg']


def test_the_fallback_goes_down_until_a_mode_fits(video):
    """Only the smallest mode fits: each larger one is tried once, largest first."""
    result = video.run(script(WEBCAM, 'nobandwidth setmode 20000\ndigitize 640 480'))
    assert result.modes_tried() == ['MJPG 640x480 nobandwidth', 'MJPG 320x240 nobandwidth', 'MJPG 160x120 ok']
    assert kinds(result) == ['jpeg']


def test_the_smaller_mode_is_kept_for_the_next_picture_of_that_size(video):
    """The next picture of the size asked for comes from the stream that runs: the larger mode is not tried
    again."""
    result = video.run(script(WEBCAM, 'nobandwidth start 100000\ndigitize 640 480\ndigitize 640 480'))
    assert result.modes_tried() == ['MJPG 640x480 ok', 'MJPG 320x240 ok']
    assert result.starts() == ['nobandwidth', 'ok']
    assert kinds(result) == ['jpeg', 'jpeg']


def test_the_default_steps_down_too(video):
    """No size asked for, and the camera's default does not fit: the next smaller mode is taken."""
    result = video.run(script(WEBCAM, 'nobandwidth setmode 100000\ndigitize 0 0'))
    assert result.modes_tried() == ['MJPG 640x480 nobandwidth', 'MJPG 320x240 ok']


def test_no_mode_that_fits_is_an_error(video):
    """Not even the smallest mode fits: every mode is tried once, and the picture is VHI_ERR_COULD_NOT_INIT."""
    result = video.run(script(WEBCAM, 'nobandwidth setmode 1\ndigitize 640 480'))
    assert result.modes_tried() == ['MJPG 640x480 nobandwidth', 'MJPG 320x240 nobandwidth',
                                    'MJPG 160x120 nobandwidth']
    assert result.starts() == []
    assert result.pictures() == ['none 2']


def test_a_smaller_size_asked_for_after_a_fallback_is_set_as_asked(video):
    """After a fallback, a picture of another size that fits is taken in that size."""
    result = video.run(script(WEBCAM, 'nobandwidth setmode 100000\ndigitize 640 480\ndigitize 160 120'))
    assert result.modes_tried() == ['MJPG 640x480 nobandwidth', 'MJPG 320x240 ok', 'MJPG 160x120 ok']
    assert kinds(result) == ['jpeg', 'jpeg']

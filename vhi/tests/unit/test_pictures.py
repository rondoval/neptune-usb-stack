"""VHI_DIGITIZE_PICTURE: which mode a picture is taken in, when the stream is set up again, and a picture that
does not come.

Each test gives the camera its modes, in the order it lists them, and asks for pictures as an application
does. A mode is "<format> <width>x<height>"; a JPEG picture is printed with its length, a raw one with its
size, none with its VHI error (VHI_ERR_NO_INPUT_DATA is 4).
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


def test_a_picture_comes_in_the_size_asked_for(video):
    """A size the camera has is the mode the stream starts in."""
    result = video.run(script(WEBCAM, 'digitize 320 240'))
    assert result.modes_tried() == ['MJPG 320x240 ok']
    assert result.starts() == ['ok']
    assert [picture.split()[0] for picture in result.pictures()] == ['jpeg']


def test_no_size_asked_for_gets_the_cameras_default(video):
    """0 x 0 asks for no size: the camera's default mode is taken."""
    result = video.run(script(WEBCAM, 'digitize 0 0'))
    assert result.modes_tried() == ['MJPG 640x480 ok']


def test_a_size_the_camera_lacks_gets_the_nearest(video):
    """A size the camera does not have gets the mode nearest to it."""
    result = video.run(script(WEBCAM, 'digitize 300 200'))
    assert result.modes_tried() == ['MJPG 320x240 ok']


def test_the_same_size_again_keeps_the_stream(video):
    """The next picture of the size the stream runs in neither sets the mode nor starts the stream again."""
    result = video.run(script(WEBCAM, 'digitize 320 240\ndigitize 320 240'))
    assert result.modes_tried() == ['MJPG 320x240 ok']
    assert result.starts() == ['ok']
    assert len(result.pictures()) == 2


def test_another_size_sets_the_mode_again(video):
    """A picture of another size stops the stream and starts it in that mode."""
    result = video.run(script(WEBCAM, 'digitize 320 240\ndigitize 160 120'))
    assert result.modes_tried() == ['MJPG 320x240 ok', 'MJPG 160x120 ok']
    assert result.starts() == ['ok', 'ok']


def test_a_camera_without_jpeg_gives_a_raw_picture(video):
    """A camera with only raw (YUY2) modes gives a picture of three planes, in the size of the mode."""
    result = video.run(script('''
        mode YUY2 640 480 default
        mode YUY2 320 240
    ''', 'digitize 320 240'))
    assert result.modes_tried() == ['YUY2 320x240 ok']
    assert result.pictures() == ['yuv 320x240']


def test_a_frame_that_comes_late_is_the_picture(video):
    """While the driver waits for a frame, one that comes is the picture."""
    result = video.run(script(WEBCAM, 'reads hold\ndigitize 320 240\nframe'))
    assert result.count('read waits') == 1
    assert [picture.split()[0] for picture in result.pictures()] == ['jpeg']


def test_a_picture_that_does_not_come_ends_at_the_timeout(video):
    """No frame before the driver's timer runs out: the read is aborted, the stream stopped, and the picture is
    VHI_ERR_NO_INPUT_DATA."""
    result = video.run(script(WEBCAM, 'reads hold\ndigitize 320 240\ntimeout'))
    assert result.lines_from('timeout', 4) == ['timeout', 'read aborted', 'stop', 'picture none 4']


def test_the_picture_after_a_timeout_starts_the_stream_again(video):
    """The stream stopped at a timeout is started again for the next picture, in the mode it had."""
    result = video.run(script(WEBCAM, 'reads hold\ndigitize 320 240\ntimeout\ndigitize 320 240\nframe'))
    assert result.modes_tried() == ['MJPG 320x240 ok']
    assert result.starts() == ['ok', 'ok']
    assert [picture.split()[0] for picture in result.pictures()] == ['none', 'jpeg']

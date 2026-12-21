"""Ctrl-C while the driver waits for a picture: the wait ends at once, and the break is left set for the
application to see.

A break that was set already when the wait began does not end it: a program that never clears its break
still gets pictures. The script's "break" gives the task a break, as Ctrl-C in its Shell does; "break set"
follows a picture when the task's break is set after it. VHI_ERR_NO_INPUT_DATA is 4.
"""
import textwrap

import pytest

pytestmark = pytest.mark.unit

WEBCAM = '''
    mode MJPG 640 480 default
    mode MJPG 320 240
'''


def script(*parts):
    """A runner script from blocks of lines, the handle opened first and closed last."""
    return 'open\n' + ''.join(textwrap.dedent(part).strip() + '\n' for part in parts) + 'close\n'


def kinds(result):
    """The kind of each picture: "jpeg", "yuv" or "none"."""
    return [picture.split()[0] for picture in result.pictures()]


def test_a_break_ends_the_wait_and_stays_set(video):
    """A break during the wait aborts the read and stops the stream, as a timeout does, without waiting for
    the timer; the picture is VHI_ERR_NO_INPUT_DATA and the break is still set after it."""
    result = video.run(script(WEBCAM, 'reads hold\ndigitize 320 240\nbreak'))
    assert result.lines_from('read waits', 5) == ['read waits', 'read aborted', 'stop', 'picture none 4',
                                                  'break set']
    assert result.count('timeout') == 0


def test_a_break_set_before_the_picture_does_not_end_the_wait(video):
    """A break the task had before it asked for the picture does not end the wait: the frame that comes is the
    picture, and the break is still set."""
    result = video.run(script(WEBCAM, 'reads hold\nbreak\ndigitize 320 240\nframe'))
    assert kinds(result) == ['jpeg']
    assert result.count('break set') == 1


def test_the_picture_after_a_break_starts_the_stream_again(video):
    """The stream a break stopped is started again for the next picture, which the break left set does not
    end."""
    result = video.run(script(WEBCAM, 'reads hold\ndigitize 320 240\nbreak\ndigitize 320 240\nframe'))
    assert result.modes_tried() == ['MJPG 320x240 ok']
    assert result.starts() == ['ok', 'ok']
    assert kinds(result) == ['none', 'jpeg']

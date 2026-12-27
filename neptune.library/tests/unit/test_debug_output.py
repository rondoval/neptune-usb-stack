"""include/debug.h: what a print writes to Emu68's log. Whole strings where the device tree names a port for them
and Emu68 can read the text, single bytes everywhere else, and the same text either way."""
import re
import string

import pytest

from harness import debugport

pytestmark = pytest.mark.m68k

STRING_PORT, BYTE_PORT, DEFAULT_PORT = 0x00BFFF04, 0xF4100000, 0xDEADBEEF
MOST = 127      # characters in one string: NEP_DEBUG_LINE_BYTES without the NUL
LENGTHS = [0, 1, MOST - 1, MOST, MOST + 1, 2 * MOST, 2 * MOST + 1, 300]


def letters(length):
    """The text the program prints."""
    return (string.ascii_lowercase * (length // 26 + 1))[:length]


@pytest.fixture(scope='module', autouse=True)
def leg():
    """A missing tool fails the tests: a skip would hide that nothing was tested."""
    why = debugport.unavailable()
    assert why is None, f'the m68k leg needs docker, vamos and the toolchain image: {why}'


def test_a_text_goes_out_as_strings_no_longer_than_the_buffer():
    for length, printed in zip(LENGTHS, debugport.prints('strings', 'pi', *LENGTHS), strict=True):
        text = letters(length)
        assert printed.strings == [text[start:start + MOST] for start in range(0, length, MOST)]
        assert (printed.text, printed.ports) == ('', {STRING_PORT} if length else set())


@pytest.mark.parametrize('diag, port', [('bytes', BYTE_PORT), ('short', DEFAULT_PORT), ('empty', DEFAULT_PORT),
                                        ('nonode', DEFAULT_PORT), ('nothing', DEFAULT_PORT)])
def test_without_the_string_port_every_character_goes_to_the_debug_port(diag, port):
    for length, printed in zip(LENGTHS, debugport.prints(diag, 'pi', *LENGTHS), strict=True):
        assert (printed.strings, printed.text) == ([], letters(length))
        assert printed.ports == ({port} if length else set())


def test_emu68_gets_no_string_from_the_amigas_ram():
    """Emu68 reads the string inside its exception handler, where an access to the Amiga's bus is a second one."""
    for length, printed in zip(LENGTHS, debugport.prints('strings', 'amiga', *LENGTHS), strict=True):
        assert (printed.strings, printed.text) == ([], letters(length))
        assert printed.ports == ({BYTE_PORT} if length else set())


def test_a_debug_line_is_its_place_and_its_message():
    place, message = debugport.prints('strings', 'pi', 'kprintf')[0].strings
    assert re.fullmatch(r'\S*debugport\.c:testPrint/\d+: ', place)
    assert message == 'value 42~'

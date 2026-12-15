"""Python side of the host library: the script runner (tests/host/script.c), one call per operation.

A Session keeps what it ran and what came back, so the m68k leg can run the same script and compare.
"""
import ctypes

OUTPUT_START = 65536


class ScriptError(Exception):
    """The runner could not read a line; the message is its "error" line."""


class Host:
    """The host library's entry point."""

    def __init__(self, path):
        self.lib = ctypes.CDLL(str(path))
        self.lib.bthciHostScript.argtypes = [ctypes.c_char_p, ctypes.c_char_p, ctypes.c_uint32]
        self.lib.bthciHostScript.restype = ctypes.c_uint32
        self.lib.bthciHostCoverageFlush.restype = None

    def flush(self):
        """Have the coverage build write its counts now."""
        self.lib.bthciHostCoverageFlush()

    def run(self, script):
        """Run a script; its output lines. The buffer grows until the output fits."""
        size = OUTPUT_START
        while True:
            out = ctypes.create_string_buffer(size)
            needed = self.lib.bthciHostScript(script.encode('ascii'), out, size)
            if needed < size:
                lines = out.value.decode('ascii').splitlines()
                if lines and lines[-1].startswith('error '):
                    raise ScriptError(lines[-1])
                return lines
            size = needed + 1


def hexed(octets):
    """Octets as the runner writes them: hex, or "-" for none."""
    return octets.hex() if octets else '-'


def unhexed(text):
    """The runner's hex back into octets."""
    return b'' if text == '-' else bytes.fromhex(text)


class Session:
    """Operations on the runner's frame and ring, as Python calls, with the transcript kept."""

    def __init__(self, host):
        self.host = host
        self.script = []
        self.output = []

    def do(self, line):
        """Run one line; its output lines."""
        lines = self.host.run(line)
        self.script.append(line)
        self.output += lines
        return lines

    def frame(self, kind, size):
        """A new frame of the kind ('command', 'acl' or 'event') with a buffer of size octets."""
        self.do(f'frame {kind} {size}')

    def want(self, max_packet):
        """How much the frame asks the pipe for, for an endpoint of that maximum packet size."""
        return int(self.do(f'want {max_packet}')[0].split()[1])

    def feed(self, transfer):
        """One transfer into the frame: ([(type, packet)] given, whether the stream was whole, the fill)."""
        lines = self.do(f'feed {hexed(transfer)}')
        packets = [(int(line.split()[1]), unhexed(line.split()[2])) for line in lines[:-1]]
        _, whole, fill = lines[-1].split()
        return packets, whole == '1', int(fill)

    def reset(self):
        """Drop the frame's packet under assembly; the fill."""
        return int(self.do('reset')[0].split()[1])

    def stated(self, kind, octets):
        """The length the header of a packet of that kind states, 0 when octets are too few."""
        return int(self.do(f'stated {kind} {hexed(octets)}')[0].split()[1])

    def ring(self, size):
        """A new, empty ring of size octets."""
        self.do(f'ring {size}')

    def put(self, packet_type, packet):
        """A packet into the ring: (whether it fit, the fill)."""
        _, stored, fill = self.do(f'put {packet_type} {hexed(packet)}')[0].split()
        return stored == '1', int(fill)

    def take(self):
        """The ring's oldest packet, type octet first, or None when the ring is empty."""
        words = self.do('take')[0].split()
        return unhexed(words[2]) if int(words[1]) else None

    def drop(self):
        """Drop the ring's oldest packet: (its length with the type octet, 0 when empty; the fill)."""
        _, length, fill = self.do('drop')[0].split()
        return int(length), int(fill)

    def clear(self):
        """Empty the ring; the fill."""
        return int(self.do('clear')[0].split()[1])

    def fail(self, second, pause):
        """A transfer that failed in that second, with the pause that ends a row: the failures in a row."""
        return int(self.do(f'fail {second} {pause}')[0].split()[1])

    def worked(self):
        """A transfer that worked."""
        self.do('worked')

    def transcript(self):
        """The script run so far, and the output it gave."""
        return '\n'.join(self.script) + '\n', self.output

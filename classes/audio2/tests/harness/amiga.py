"""The hardware suite's device under test (test-strategy §9): the Amiga reached through amimcp's Python client
(its server/amiga.py), the class and its tools pushed to RAM: and read back, rig calls judged by their grammar.

Everything the suite puts on the Amiga lives in RAM:uac2, which a reboot empties: no system drawer is touched.
The rig loads the class from there and lets it go again.
"""
import json
import os
import pathlib
import sys
import time

from harness import build
from harness.results import HarnessError, Result

RAM = 'RAM:uac2'
INSTALLED = 'DEVS:USBClasses/usbaudio2.usbclass'
ARTEFACTS = {                                # build tree path -> name in RAM
    'classes/audio2/usbaudio2.usbclass': 'usbaudio2.usbclass',
    'classes/audio2/tests/rig/USBAudio2Test': 'USBAudio2Test',
}
BUILD = pathlib.Path(os.environ.get('UAC_BUILD', build.NEPTUNE / 'build'))   # UAC_BUILD: another build tree
RANGE_BYTES = 8 << 20                        # a ranged read's piece: under the agent's 16 MiB frame
DETACHED_OUT = f'{RAM}/detached.out'
DETACHED_POLL = 5                            # seconds between looks at a detached rig's output


class Unreachable(HarnessError):
    """The agent did not answer."""


def client(server, amimcp):
    """A connected amimcp client for @server: its address and token from AMIGA_HOST, AMIGA_PORT and
    AMIGA_TOKEN, else from the server's registration in ~/.claude.json."""
    sys.path.insert(0, str(pathlib.Path(amimcp) / 'server'))
    import amiga  # noqa: E402
    host = os.environ.get('AMIGA_HOST')
    port = int(os.environ.get('AMIGA_PORT', '7846'))
    token = os.environ.get('AMIGA_TOKEN', '')
    if not host:
        registered = json.loads(pathlib.Path('~/.claude.json').expanduser().read_text())['mcpServers'][server]['env']
        host, port, token = registered['AMIGA_HOST'], int(registered.get('AMIGA_PORT', port)), registered['AMIGA_TOKEN']
    return amiga.Amiga(host=host, port=port, token=token, timeout=60.0)


class Device:
    """The Amiga under test."""

    def __init__(self, connection):
        self.amiga = connection

    def run(self, command, timeout=60):
        """Run a shell command: (return code, output)."""
        try:
            return self.amiga.exec_command(command, timeout)
        except OSError as error:
            raise Unreachable(f'the Amiga did not answer: {error}') from error

    def put(self, data, remote):
        """Write a file and read it back."""
        self.amiga.write_file(remote, data)
        if self.amiga.read_file(remote) != data:
            raise HarnessError(f'{remote} did not read back as written')

    def read(self, remote):
        return self.amiga.read_file(remote)

    def read_range(self, remote, offset, length):
        """Up to @length bytes from @offset; fewer at the end of the file."""
        return self.amiga.read_range(remote, offset, length)

    def read_large(self, remote):
        """A file of any size, in ranged pieces: a short piece is the end."""
        pieces = []
        while True:
            piece = self.read_range(remote, sum(len(part) for part in pieces), RANGE_BYTES)
            pieces.append(piece)
            if len(piece) < RANGE_BYTES:
                return b''.join(pieces)

    def install(self):
        """Push the class and its tools to RAM:uac2 from the build tree."""
        self.run(f'MakeDir {RAM}')
        for local, name in ARTEFACTS.items():
            path = BUILD / local
            if not path.exists():
                raise HarnessError(f'{path} is not built: ./build.sh --build first')
            self.put(path.read_bytes(), f'{RAM}/{name}')

    def rig(self, *words, timeout=60):
        """One USBAudio2Test call, judged by its grammar."""
        code, text = self.run(f'{RAM}/USBAudio2Test ' + ' '.join(words), timeout)
        return Result(code, text)

    def rig_start(self, *words, out=DETACHED_OUT):
        """Start a rig call with Run, so the agent stays free while it runs; its output goes to @out."""
        self.run(f'Delete {out} QUIET')
        self.run(f'Run >NIL: {RAM}/USBAudio2Test >{out} ' + ' '.join(words))

    def rig_finish(self, timeout, out=DETACHED_OUT):
        """Poll a started rig call's output until it ends in PASS or FAIL (the file is locked while the rig
        writes it)."""
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            time.sleep(DETACHED_POLL)
            try:
                text = self.read(out).decode('latin-1')
            except Exception:              # the agent's error for a file the rig still holds
                continue
            if text.rstrip().endswith(('PASS', 'FAIL')):
                return Result(0, text)
        raise HarnessError(f'the started rig call writing {out} did not end within {timeout} s')

    def rig_detached(self, *words, timeout):
        """A long rig call, started with Run and polled until it ends."""
        self.rig_start(*words)
        return self.rig_finish(timeout)

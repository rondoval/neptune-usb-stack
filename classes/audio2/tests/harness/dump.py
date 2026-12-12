"""Reading the class's dump (design §15.2) back, so tests can check its parts by name."""
import re

# a control row as uacDiagControls() writes it: the address, access, owner, then what the cache holds
CONTROL_ROW = re.compile(r'entity (\d+) (.+?) channel (\d+) (rw|r)(?: owner (\w+))?(.*)$')
CACHED_NUMBERS = re.compile(r' (value|range|to|by|wrote|read) (-?\d+)')
CACHED_BANDS = re.compile(r' band (\d+) (-?\d+)')
CACHED_FLAGS = ('not read', 'default', 'left alone', 'unusable', 'no dB', 'constant', 'lowest mutes', 'linear',
                'dB scale fixed', 'range fixed', 'range failed', 'resolution fixed', 'minimum fixed', 'written at bind')

# an open pair's items as uacDiagOpenPair() writes them
OPEN_PAIR = re.compile(
    r'pair (?P<index>\d+) (?P<state>\w+) rate (?P<rate>\d+) interface (?P<interface>\d+)'
    r' alternate (?P<alternate>\d+) pacing (?P<pacing>\w+) clock (?P<clock>\w+)(?P<gone> gone)?'
    r' ring (?P<ring>\d+) low water (?P<low_water>\d+)\s+'
    r'packets (?P<packets>\d+) frames (?P<frames>\d+) underruns (?P<underruns>\d+) raised (?P<raised>\d+)'
    r' failed (?P<failed>\d+) fill (?P<fill>\d+) to (?P<to>\d+)\s+'
    r'passes (?P<passes>\d+) skipped (?P<skipped>\d+) refused (?P<refused>\d+) held (?P<held>\d+)'
    r' timed (?P<timed>\d+)'
    r' partner failed (?P<partner_failed>\d+) counts (?P<partner_counts>\d+)\s+'
    r'feedback shift (?P<shift>-?\d+) latest (?P<latest>[0-9a-f]+) lowest (?P<lowest>[0-9a-f]+)'
    r' highest (?P<highest>[0-9a-f]+) accepted (?P<accepted>\d+) rejected (?P<rejected>\d+)'
    r' fifo dry (?P<fifo_dry>\d+) dropped (?P<dropped>\d+) least (?P<fifo_least>\d+) gain (?P<gain>[0-9a-f]+)\s+'
    r'supervisor checked (?P<checked>\d+) recovered (?P<recovered>\d+) failed (?P<gave_up>\d+)'
    r'(?:\s+capture interface (?P<capture_interface>\d+) alternate (?P<capture_alternate>\d+)'
    r'(?P<shared> shared with the partner)?(?P<idle> idle)? ring (?P<capture_ring>\d+)'
    r' recorded (?P<capture_left>\d+) (?P<capture_right>\d+)\s+intervals (?P<capture_intervals>\d+)'
    r' bytes (?P<capture_bytes>\d+) overruns (?P<capture_overruns>\d+) failed (?P<capture_failed>\d+)'
    r' blocks (?P<capture_blocks>\d+) silent (?P<capture_silent>\d+))?')
OPEN_PAIR_WORDS = ('state', 'pacing', 'clock')
OPEN_PAIR_HEX = ('latest', 'lowest', 'highest', 'gain')


class Dump:
    """A dump split into its sections."""

    def __init__(self, text):
        self.text = text
        self.sections = {}
        current = None
        for line in text.splitlines():
            if line and not line.startswith(' '):
                current = self.sections.setdefault(line, [])
            elif current is not None:
                current.append(line)

    def items(self, section):
        """The section's item lines, without their two-space indent; nested lines stay indented."""
        return [line[2:] for line in self.sections.get(section, [])]

    def fault(self):
        return re.search(r'fault (.*?),', self.text).group(1)

    def entities(self):
        """Entity ID -> its line, without the ID."""
        found = {}
        for line in self.items('entities'):
            number, _, rest = line.partition(' ')
            found[int(number)] = rest
        return found

    def drops(self):
        """(offset, entity, reason) for each dropped descriptor."""
        found = []
        for line in self.items('dropped'):
            match = re.match(r'offset (\d+) entity (\d+): (.*)', line)
            if match:
                found.append((int(match.group(1)), int(match.group(2)), match.group(3)))
        return found

    def reasons(self):
        return [reason for _, _, reason in self.drops()]

    def controls(self):
        """(entity, kind, channel, access) for each control row."""
        found = []
        for line in self.items('controls'):
            match = CONTROL_ROW.match(line)
            found.append((int(match.group(1)), match.group(2), int(match.group(3)), match.group(4)))
        return found

    def cached(self):
        """(entity, kind, channel) -> what the control cache holds of the row: its numbers by name (value,
        range, to, by, wrote, read), 'flags', the set of flags named, and for a graphic equalizer 'bands', its
        bands present by number with their raw values."""
        found = {}
        for line in self.items('controls'):
            match = CONTROL_ROW.match(line)
            rest = match.group(6)
            row = {key: int(value) for key, value in CACHED_NUMBERS.findall(rest)}
            row['bands'] = {int(band): int(value) for band, value in CACHED_BANDS.findall(rest)}
            row['flags'] = {flag for flag in CACHED_FLAGS if f' {flag}' in rest}
            found[(int(match.group(1)), match.group(2), int(match.group(3)))] = row
        return found

    def streams(self):
        """Interface number -> {'line': its line, 'alternates': {number: the alternate's text}}."""
        found = {}
        stream = None
        alternate = None
        for line in self.items('streams'):
            if line.startswith('interface'):
                stream = found.setdefault(int(line.split()[1]), {'line': line, 'alternates': {}})
            elif line.strip().startswith('alternate'):
                alternate = int(line.split()[1].rstrip(':'))
                stream['alternates'][alternate] = line.strip()
            else:
                stream['alternates'][alternate] += '\n' + line.strip()
        return found

    def owners(self):
        """(entity, kind, channel) -> owner, for each control row."""
        found = {}
        for line in self.items('controls'):
            match = CONTROL_ROW.match(line)
            if match.group(5):
                found[(int(match.group(1)), match.group(2), int(match.group(3)))] = match.group(5)
        return found

    def pairs(self):
        """The port map's pairs, each its lines joined."""
        found = []
        for line in self.items('port map'):
            if line.startswith('pair'):
                found.append(line)
            else:
                found[-1] += '\n' + line.strip()
        return found

    def alternate(self, interface, number):
        return self.streams()[interface]['alternates'][number]

    def open_pairs(self):
        """Port map index -> an open pair's items by name: the state, pacing and clock as words, the feedback
        values as 16.16 numbers, the rest as numbers; the record half's as capture_*, 'shared' when the implicit
        partner carries it, 'idle' while its own endpoint doesn't run, and 'gone' once the device went."""
        found = {}
        for match in OPEN_PAIR.finditer('\n'.join(self.items('open pairs'))):
            pair = {}
            for key, value in match.groupdict().items():
                if key in ('shared', 'idle', 'gone'):
                    pair[key] = value is not None
                elif value is None:
                    continue
                elif key in OPEN_PAIR_WORDS:
                    pair[key] = value
                else:
                    pair[key] = int(value, 16 if key in OPEN_PAIR_HEX else 10)
            found[pair['index']] = pair
        return found

"""Python side of the host library (test-strategy §4): bytes and text in, bytes and text out."""
import ctypes

DUMP_DESCRIPTORS, DUMP_SUMMARY = 0x01, 0x02     # UACDUMPF_DESCRIPTORS, UACDUMPF_SUMMARY (diag/uac_diag.h)


class HostError(Exception):
    """The library refused an input; the message is its own."""


class Host:
    """The host library's entry points."""

    def __init__(self, path):
        self.lib = ctypes.CDLL(str(path))
        self.lib.uac_host_set_text.argtypes = [ctypes.c_char_p, ctypes.c_int, ctypes.c_char_p,
                                               ctypes.c_int]
        self.lib.uac_host_set_text.restype = ctypes.c_int
        # the class's own functions return UWORD-sized BOOLs and ULONGs
        self.lib.uacRange20Decode.restype = ctypes.c_uint32
        self.lib.uacRatesFromSubranges.restype = ctypes.c_uint32

    def _text_out(self, function, *args):
        """Call an entry point whose last two arguments are an output buffer and its size."""
        out = ctypes.create_string_buffer(65536)
        needed = function(*args, out, len(out))
        if needed < 0:
            raise HostError(out.value.decode('latin-1'))
        return out.value.decode('latin-1')

    def _text_call(self, function, data, *args):
        """Call an entry point that writes text, growing the buffer until the text fits."""
        size = 65536
        while True:
            out = ctypes.create_string_buffer(size)
            needed = function(data, len(data), *args, out, size)
            if needed < 0:
                raise HostError(out.value.decode('latin-1'))
            if needed < size:
                return out.value.decode('latin-1')
            size = needed + 1

    def set_text(self, text):
        """Read a descriptor-set text and return it as the class writes it."""
        return self._text_call(self.lib.uac_host_set_text, text.encode('latin-1'))

    STORE_COUNTS = ('strings', 'replies', 'text_used', 'data_used', 'lost')    # enum HostStoreCount

    def store_attach(self):
        """Attach the test store to its set, empty, as a binding does after the gather."""
        self.lib.uac_host_store_attach()

    def store_add_string(self, index, text):
        """Add a string to the test store; False if it was refused."""
        return bool(self.lib.uac_host_store_add_string(index, text.encode('latin-1')))

    def store_add_reply(self, request, value, index, data=b'', error=0):
        """Record a reply in the test store; False if it found no room."""
        return bool(self.lib.uac_host_store_add_reply(request, value, index, ctypes.c_char_p(data), len(data),
                                                      error))

    def store_string(self, index):
        """A string's text from the test store, or None."""
        self.lib.uac_host_store_string.restype = ctypes.c_char_p
        text = self.lib.uac_host_store_string(index)
        return text.decode('latin-1') if text is not None else None

    def store_reply(self, request, value, index):
        """(place in the order recorded, bytes, error) of a reply in the test store, or None."""
        out = ctypes.create_string_buffer(0x10000)
        facts = (ctypes.c_int * 2)()
        place = self.lib.uac_host_store_reply(request, value, index, out, len(out), facts)
        return None if place < 0 else (place, out.raw[:facts[0]], facts[1])

    def store_counts(self):
        """The test store's counts by name."""
        counts = (ctypes.c_int * len(self.STORE_COUNTS))()
        self.lib.uac_host_store_counts(counts)
        return dict(zip(self.STORE_COUNTS, counts))

    def find_control(self, text, entity, kind, channel=0):
        """Bind a set; the control row found, (entity, kind, channel, access), or None."""
        found = self._text_call(self.lib.uac_host_find_control, text.encode('latin-1'), entity, kind, channel)
        return None if found == 'none' else tuple(int(field) for field in found.split())

    def find_channel(self, text, alt, position):
        """Bind a set; the channel at a position in an alternate's cluster, or None."""
        found = self._text_call(self.lib.uac_host_find_channel, text.encode('latin-1'), alt, position)
        return None if found == 'none' else int(found)

    def channel_string(self, text, alt, channel):
        """Bind a set; a channel's name string index in an alternate's cluster, 0 for none."""
        return int(self._text_call(self.lib.uac_host_channel_string, text.encode('latin-1'), alt, channel))

    def wanted_strings(self, text):
        """Bind a set; the string indices its model names."""
        return {int(index) for index in self._text_call(self.lib.uac_host_wanted_strings,
                                                         text.encode('latin-1')).split()}

    def quirks(self, vendor, product, manufacturer=None, forced_on=0, forced_off=0,
               request_pause=0xff, interface_pause=0xff):
        """The dump's quirk items for a device, after the user's forced fixes."""
        name = manufacturer.encode('latin-1') if manufacturer is not None else None
        return self._text_out(self.lib.uac_host_quirks, vendor, product, name, ctypes.c_uint(forced_on),
                              ctypes.c_uint(forced_off), request_pause, interface_pause)

    def quirk_table(self):
        """(vendor, product or None for a vendor row, bits, manufacturer prefix) per table row."""
        rows = []
        for line in self._text_out(self.lib.uac_host_quirk_table).splitlines():
            vendor, product, bits, *prefix = line.split(' ', 3)
            product = int(product, 16)
            rows.append((int(vendor, 16), None if product == 0x10000 else product, int(bits, 16),
                         prefix[0] if prefix else ''))
        return rows

    def dump(self, text, descriptors=False, summary=False):
        """Parse a descriptor-set text and return the class's dump of it; with summary, its device summary
        (UACDUMPF_SUMMARY, the device window's Device page)."""
        flags = (DUMP_DESCRIPTORS if descriptors else 0) | (DUMP_SUMMARY if summary else 0)
        return self._text_call(self.lib.uac_host_dump, text.encode('latin-1'), flags)

    def bind(self, text, scenario=None, unit=0, fail_allocation=0, mode_limit=64, fail_ahi=False, protocol=None,
             descriptors=False, messages=(), fail_status=False, summary=False):
        """Bind a set on the simulated device, dump, release: the report, by section (BindReport). With summary,
        its dump section is the device summary."""
        from harness.bindreport import BindReport
        rules = scenario.encode('latin-1') if scenario is not None else None
        lines = '\n'.join(' '.join(['m'] + [f'{b:02x}' for b in message]) for message in messages).encode('latin-1')
        report = self._text_call(self.lib.uac_host_bind, text.encode('latin-1'), rules, unit, fail_allocation,
                                 mode_limit, int(fail_ahi), int(fail_status), lines if messages else None,
                                 -1 if protocol is None else protocol,
                                 (DUMP_DESCRIPTORS if descriptors else 0) | (DUMP_SUMMARY if summary else 0))
        return BindReport(report)

    def ep0(self, text, script, scenario=None, request_pause=0, interface_pause=0, retries=0):
        """Run a script of requests through the EP0 policy: the report's sections."""
        from harness.bindreport import sections
        rules = scenario.encode('latin-1') if scenario is not None else None
        report = self._text_call(self.lib.uac_host_ep0, text.encode('latin-1'), rules, request_pause,
                                 interface_pause, retries, script.encode('latin-1'))
        return sections(report)

    @staticmethod
    def _codec_report(report):
        """A codec script's report as ([(error, value, subranges)], requests)."""
        from harness.bindreport import requests
        results = []
        for line in report['results'].splitlines():
            error, value, *rest = map(int, line.split())
            results.append((error, value, [tuple(rest[i:i + 3]) for i in range(0, len(rest), 3)]))
        return results, requests(report['requests'])

    def codec(self, text, script, scenario=None):
        """Bind a set, then send control requests through its codec: ([(error, value, subranges)], requests).
        The value is a get's, 0 for a set, a range's count; subranges are a range's (min, max, res)."""
        from harness.bindreport import sections
        rules = scenario.encode('latin-1') if scenario is not None else None
        report = sections(self._text_call(self.lib.uac_host_codec, text.encode('latin-1'), rules,
                                          script.encode('latin-1')))
        return self._codec_report(report)

    def wire(self, text, script, scenario=None):
        """Parse a set and send control requests through its version's codec, without a bind: codec()'s
        results, with every request on the wire."""
        from harness.bindreport import sections
        rules = scenario.encode('latin-1') if scenario is not None else None
        report = sections(self._text_call(self.lib.uac_host_wire, text.encode('latin-1'), rules,
                                          script.encode('latin-1')))
        return self._codec_report(report)

    def decode_status(self, text, message):
        """Decode a status message with the set's version's decoder: None for a dropped one, else (entity, kind,
        channel, interface, attribute)."""
        data = bytes(message)
        kept, *event = map(int, self._text_call(self.lib.uac_host_status, text.encode('latin-1'), data,
                                                len(data)).split())
        return tuple(event) if kept else None

    def controls(self, text, script, scenario=None):
        """Bind a set, which reads its control cache, then run cache operations ("read 3", "set 3 -256", "todb 3
        -256", "fromdb 3 -256", "dbrange 3", "range 3", "fix <entity> <kind> <channel> <fix> <min> <max> <res>"):
        (the answers, the rows as dicts, the requests since the bind began)."""
        from harness.bindreport import requests, sections
        rules = scenario.encode('latin-1') if scenario is not None else None
        report = sections(self._text_call(self.lib.uac_host_controls, text.encode('latin-1'), rules,
                                          script.encode('latin-1')))
        answers = [line.split() for line in report['results'].splitlines()]
        keys = ('row', 'owner', 'flags', 'value', 'min', 'max', 'res', 'written', 'read_back', 'sequence')
        rows = [dict(zip(keys, map(int, line.split()))) for line in report['rows'].splitlines()]
        return answers, rows, requests(report['requests'])

    def units(self, operations):
        """Run takes ("take [<stored>]") and gives ("give <unit>"), hex numbers, on a new unit map: a result
        per operation, the unit or -1 for a take, 0 for a give."""
        results = (ctypes.c_int * len(operations))()
        count = self.lib.uac_host_units('\n'.join(operations).encode('latin-1'), results, len(operations))
        if count < 0:
            raise HostError('a unit script line does not read')
        return list(results[:count])

    def names(self, text, scenario=None):
        """Bind a set and ask for each row's names as the device window does (UACCMD_CTRL_NAME): a dict with
        'rows', one (unit, place, [pin names], a pin past the last, label) per row (pins and past empty but for
        selectors); 'past', what a row past the last gets; 'bands', the band names; 'outside', what the band
        numbers either side of them get."""
        from harness.bindreport import sections
        rules = scenario.encode('latin-1') if scenario is not None else None
        lines = sections(self._text_call(self.lib.uac_host_names, text.encode('latin-1'), rules))['names']
        found = {'rows': []}
        for line in lines.splitlines():
            word, rest = line.split(' ', 1)
            if word == 'past':
                found['past'] = rest
            elif word == 'bands':
                bands, outside = rest.split(' | ')
                found['bands'], found['outside'] = bands.split('; '), outside.split(' ')
            else:
                fields = rest.split(' ', 1)[1].split(' | ')
                pins = fields[3].split('; ') if len(fields) > 4 else []
                found['rows'].append((fields[0], fields[1], pins, fields[4] if len(fields) > 4 else None,
                                      fields[2]))
        return found

    def pair(self, text, script, scenario=None, fail_iso=False):
        """Bind a set and run pair commands ("open <AudioID hex> <rate> [<pass>]", "start [<player Hz>]", "stop",
        "close"): a BindReport-like set of sections, the results as [(verb, result, rate)]."""
        from harness.bindreport import requests, sections
        from harness.dump import Dump
        rules = scenario.encode('latin-1') if scenario is not None else None
        report = sections(self._text_call(self.lib.uac_host_pair, text.encode('latin-1'), rules,
                                          '\n'.join(script).encode('latin-1'), int(fail_iso)))
        results = []
        for line in report['results'].splitlines():
            words = line.split()
            if words[0] in ('control', 'query'):
                results.append((words[0], int(words[1]), int(words[2])))
            else:
                results.append((words[0], int(words[1]), int(words[3])))
        released = dict((k, int(v)) for k, v in (line.split()[:2] for line in report['released'].splitlines()
                                                  if not line.startswith('unused')))
        return results, requests(report['requests']), Dump(report['dump']), report['log'].splitlines(), released

    def status(self, text, script, scenario=None):
        """Bind a set and run pair commands with the Status page's ("status", "watch <0|1>", "poll"): the results
        as [(verb, result, number)], the text every "status" gave, the requests after the bind."""
        from harness.bindreport import requests, sections
        rules = scenario.encode('latin-1') if scenario is not None else None
        report = sections(self._text_call(self.lib.uac_host_pair, text.encode('latin-1'), rules,
                                          '\n'.join(script).encode('latin-1'), 0))
        results = [(w[0], int(w[1]), int(w[3])) for w in (line.split() for line in report['results'].splitlines())
                   if w[0] not in ('control', 'query')]
        return results, report['status'], requests(report['requests'])

    def ring(self, ring, subslot, channels, script, *, packet):
        """Run a capture ring script ("in <bytes>", "fail <bytes>", "take <frames>", "held", "drop") on a ring of
        @ring bytes, sized for packets of up to @packet bytes (the mirror tail's size): a result line per step."""
        text = '\n'.join([f'ring {ring} {subslot} {channels} {packet}', *script]) + '\n'
        out = ctypes.create_string_buffer(1 << 20)
        used = self.lib.uac_host_ring(text.encode('latin-1'), out, len(out))
        if used < 0 or used >= len(out):
            raise HostError('a ring script line does not read, or its results do not fit')
        return out.value.decode('latin-1').splitlines()

    def bus(self, text, **config):
        """Bind a set and run its playback stream on the simulated bus: the results as {key: number}. A run not
        given its length runs the suite's stream time (build.stream_seconds), which the checks assume too."""
        from harness import build
        config.setdefault('seconds', build.stream_seconds(10, 30))
        words = ' '.join(f'{key}={value}' for key, value in config.items())
        result = self._text_call(self.lib.uac_host_bus, text.encode('latin-1'), words.encode('latin-1'))
        return {key: int(value) for key, value in (item.split('=') for item in result.split())}

    def kind(self, name):
        """The UACC_* number of a control kind, by the dump's name for it."""
        for number in range(64):
            if self.kind_name(number) == name:
                return number
        raise KeyError(name)

    # --- the pure arithmetic ----------------------------------------------------------------------

    def rates(self, subranges):
        """The rate list a clock's frequency subranges give, each (min, max, res)."""
        flat = [value for subrange in subranges for value in subrange]
        values = (ctypes.c_int32 * max(len(flat), 1))(*[ctypes.c_int32(v).value for v in flat])
        out = (ctypes.c_uint32 * 1024)()
        count = self.lib.uacRatesFromSubranges(values, len(subranges), out)
        return list(out[:count])

    def subranges(self, reply, width, sign, room=64):
        """The subranges of a 2.0 RANGE answer that came whole, as (min, max, res)."""
        out = (ctypes.c_int32 * (3 * room))()
        count = self.lib.uacRange20Decode(bytes(reply), len(reply), width, int(sign), out, room)
        return [tuple(out[3 * i:3 * i + 3]) for i in range(count)]

    def db_to_fixed(self, db256):
        self.lib.uacDbToFixed.restype = ctypes.c_int32
        return self.lib.uacDbToFixed(ctypes.c_int32(db256))

    def fixed_to_db(self, factor):
        self.lib.uacFixedToDb.restype = ctypes.c_int32
        return self.lib.uacFixedToDb(ctypes.c_int32(factor))

    def nominal(self, rate, intervals_per_second):
        self.lib.uacNominal.restype = ctypes.c_uint32
        return self.lib.uacNominal(ctypes.c_uint32(rate), ctypes.c_uint32(intervals_per_second))

    def pace(self, step, count):
        """Frames per interval for @count intervals at a 16.16 step."""
        out = (ctypes.c_uint32 * count)()
        self.lib.uac_host_pace(ctypes.c_uint32(step), count, out)
        return list(out)

    def pace_nominal(self, rate, intervals_per_second, count):
        """Frames per interval for @count intervals at the nominal rate."""
        out = (ctypes.c_uint32 * count)()
        self.lib.uac_host_pace_nominal(ctypes.c_uint32(rate), ctypes.c_uint32(intervals_per_second), count, out)
        return list(out)

    def feedback(self, nominal, max_frames, service_shift, packets, quirk_bits=0):
        """Feed (bytes, failed) transfers to a decoder: the word after each, and the final counters."""
        count = len(packets)
        data = b''.join(bytes(p).ljust(4, b'\0')[:4] for p, _ in packets)
        lengths = (ctypes.c_int * count)(*[len(p) for p, _ in packets])
        failed = bytes(int(f) for _, f in packets)
        words = (ctypes.c_uint32 * count)()
        out = ctypes.create_string_buffer(256)
        self.lib.uac_host_feedback(ctypes.c_uint32(nominal), ctypes.c_uint32(max_frames), service_shift,
                                   ctypes.c_uint32(quirk_bits), data, lengths, failed, count, words, out, 256)
        counters = dict(item.split('=') for item in out.value.decode().split())
        return list(words), {key: int(value) for key, value in counters.items()}

    def fifo(self, operations):
        """Run pushes (counts) and pulls (None): per push True/False, per pull a count or None."""
        count = len(operations)
        ops = (ctypes.c_int32 * count)(*[-1 if op is None else op for op in operations])
        results = (ctypes.c_int32 * count)()
        out = ctypes.create_string_buffer(256)
        self.lib.uac_host_fifo(ops, count, results, out, 256)
        shaped = [bool(r) if op is not None else (None if r < 0 else r) for op, r in zip(operations, results)]
        counters = dict(item.split('=') for item in out.value.decode().split())
        return shaped, {key: int(value) for key, value in counters.items()}

    def play(self, bits, subslot, route, frames, in_channels, gain=None):
        """Convert AHI frames (lists of slot values) into device bytes."""
        import struct
        code = 'h' if bits == 16 else 'i'
        data = struct.pack(f'={len(frames) * in_channels}{code}', *[v for f in frames for v in f])
        out = ctypes.create_string_buffer(len(frames) * len(route) * subslot)
        flat = bytes(v for pair in route for v in pair)
        result = self.lib.uac_host_play(bits, subslot, int(gain is not None), ctypes.c_uint32(gain or 0),
                                        in_channels, len(route), flat, data, len(frames), out)
        if result < 0:
            raise HostError('no playback routine')
        return out.raw

    def capture(self, subslot, data, frames, frame_bytes, left, right):
        """Convert device bytes into AHI's 16-bit stereo: a list of (left, right)."""
        out = (ctypes.c_int16 * (2 * frames))()
        if self.lib.uac_host_capture(subslot, bytes(data), frames, frame_bytes, left, right, out) < 0:
            raise HostError('no capture routine')
        return [(out[2 * i], out[2 * i + 1]) for i in range(frames)]

    def route(self, kind, channels, first=0, positions=()):
        """A route table: (A, B) per device channel. kind: 'mono', 'pair', 'all' or '7.1'."""
        out = ctypes.create_string_buffer(2 * channels)
        codes = {'mono': 0, 'pair': 1, 'all': 2, '7.1': 3}
        self.lib.uac_host_route(codes[kind], channels, first, bytes(positions).ljust(channels, b'\0'), out)
        return [(out.raw[2 * i], out.raw[2 * i + 1]) for i in range(channels)]

    def walk(self, text, start, direction, policy, pin=0, stop_at=0):
        """Walk a set's graph: the (from, to) edges visited, in order, and how the walk ended."""
        directions = {'upstream': 0, 'downstream': 1, 'clock': 2}
        policies = {'fails': 0, 'skips': 1}
        result = self._text_call(self.lib.uac_host_walk, text.encode('latin-1'), start, directions[direction],
                                 policies[policy], pin, stop_at)
        *visits, _, end = result.split()
        return [tuple(int(n) for n in visit.split('>')) for visit in visits], end

    def steps(self, count, fail_at=-1, no_undo=0):
        """Run a logged step sequence: (error, log)."""
        out = ctypes.create_string_buffer(512)
        error = self.lib.uac_host_steps(count, fail_at, no_undo, out, 512)
        return error, out.value.decode()

    def machine(self, machine, state, event):
        """The next state of a class state machine, or None when the event is refused."""
        names = {'binding': 0, 'pair': 1, 'domain': 2}
        result = self.lib.uac_host_machine(names[machine], state, event)
        return None if result < 0 else result

    # --- settings chunks --------------------------------------------------------------------------

    CHUNKS = {'defaults': 0x55413244, 'device': 0x55413253, 'values': 0x55413256}   # 'UA2D', 'UA2S', 'UA2V'

    def settings_write(self, which, **fields):
        """A chunk from the built-in values with @fields changed (byte arrays as lists)."""
        text = ' '.join(f'{k}={",".join(map(str, v)) if isinstance(v, (list, tuple)) else v}'
                        for k, v in fields.items())
        out = ctypes.create_string_buffer(512)
        size = self.lib.uac_host_settings_write(ctypes.c_uint32(self.CHUNKS[which]), text.encode(), out, 512)
        return out.raw[:size]

    def settings_read(self, which, chunk, length=None):
        """The struct a chunk (or None) reads into, as {field: value}; byte arrays as lists. @length: the bytes the
        store says it holds, when fewer than the chunk's."""
        out = ctypes.create_string_buffer(1024)
        data = bytes(chunk) if chunk is not None else None
        stored = len(chunk or b'') if length is None else length
        self.lib.uac_host_settings_read(ctypes.c_uint32(self.CHUNKS[which]), data, stored, out, 1024)
        fields = {}
        for item in out.value.decode().split():
            name, value = item.split('=')
            fields[name] = [int(v) for v in value.split(',')] if ',' in value else int(value)
        return fields

    def settings_layout(self, which):
        """A settings struct's fields in memory order, as its chunk holds them: (name, offset, size)."""
        out = ctypes.create_string_buffer(1024)
        self.lib.uac_host_settings_layout(ctypes.c_uint32(self.CHUNKS[which]), out, 1024)
        return [(name, int(offset), int(size)) for name, offset, size in
                (field.split() for field in out.value.decode().split(';'))]

    def values_write(self, records):
        text = ';'.join(' '.join(map(str, r)) for r in records)
        out = ctypes.create_string_buffer(1024)
        size = self.lib.uac_host_values_write(text.encode(), out, 1024)
        return out.raw[:size]

    def values_read(self, chunk):
        out = ctypes.create_string_buffer(4096)
        count = self.lib.uac_host_values_read(bytes(chunk), len(chunk), out, 4096)
        text = out.value.decode()
        return [tuple(int(v) for v in r.split()) for r in text.split(';')] if count else []

    def plan(self, text, interface, rate, hifi=False, latency=2, pass_frames=960):
        """Plan a stream: {key: value} (numbers as ints), or {'error': n}."""
        result = self._text_call(self.lib.uac_host_plan, text.encode('latin-1'), interface, rate, int(hifi), latency,
                                 pass_frames)
        fields = dict(item.split('=') for item in result.split())
        return {k: (int(v) if v.lstrip('-').isdigit() else v) for k, v in fields.items()}

    ATTRIBUTES = ['bits', 'frequencies', 'frequency', 'index', 'record', 'full duplex', 'realtime',
                  'max record samples', 'min output volume', 'max output volume', 'min input gain',
                  'max input gain', 'min monitor volume', 'max monitor volume', 'inputs', 'input', 'outputs',
                  'output']

    def attr(self, text, mode, attribute, argument=0, top_rate=384000, ranges=None):
        """GetAttr's answer for a mode: a number, a name, or None for no answer."""
        known = (ctypes.c_int * 6)(*[v for pair in ranges for v in pair]) if ranges else None
        result = self._text_call(self.lib.uac_host_attr, text.encode('latin-1'), mode,
                                 self.ATTRIBUTES.index(attribute), argument, top_rate, known)
        if result == 'none':
            return None
        kind, _, value = result.partition('=')
        return int(value) if kind == 'value' else value

    def store_values(self, values=()):
        """Give the binds that follow the user's stored control values: (entity, kind, channel, raw value), and a
        graphic equalizer's band after them (UAC_EQ_FIRST_BAND on)."""
        text = '\n'.join(' '.join(str(v) for v in value) for value in values).encode('latin-1')
        if self.lib.uac_host_values(text) < 0:
            raise HostError('stored values that do not read')

    def choose_clock(self, choices=()):
        """Give the binds that follow a clock-source setting: (selector, source) pairs."""
        text = '\n'.join(f'{selector} {source}' for selector, source in choices).encode('latin-1')
        if self.lib.uac_host_clock(text) < 0:
            raise HostError('clock choices that do not read')

    def force(self, on=0, off=0):
        """Force quirk bits on and off for the parses that follow (the device settings' fixes)."""
        self.lib.uac_host_force(ctypes.c_uint(on), ctypes.c_uint(off))

    def serves(self, protocol):
        """Whether the class takes an AudioControl interface of this protocol code when Neptune offers it."""
        return bool(self.lib.uac_host_serves(protocol))

    def kind_name(self, kind):
        self.lib.uac_host_kind_name.restype = ctypes.c_char_p
        return self.lib.uac_host_kind_name(kind).decode()

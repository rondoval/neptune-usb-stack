"""Settings chunks (design §14.2): each its struct as it is in memory, after an ID and a length; written and read
back; older and newer chunks."""
import struct

import pytest

DEFAULTS_ID, DEVICE_ID, VALUES_ID = 0x55413244, 0x55413253, 0x55413256     # 'UA2D', 'UA2S', 'UA2V'
DEVICE_DEFAULTS = {'usg_Latency': 0, 'usg_TopRate': 0, 'usg_Clock': [0] * 16, 'usg_ForcedOn': 0,
                   'usg_ForcedOff': 0, 'usg_RequestPause': 255, 'usg_InterfacePause': 255, 'usg_Unit': 255}
VALUE = '=iHBBB3x'          # struct UacValue in memory: value, channel, entity, kind, band, padding
HOST_VALUES_MAX = 64        # the records tests/host/api_settings.c reads at most


def chunk(identifier, data):
    """A chunk as the store keeps it: the ID and the data's length, in memory's byte order, then the data."""
    return struct.pack('=II', identifier, len(data)) + data


def values_chunk(record, records):
    """A values chunk: the record size, then the records."""
    return chunk(VALUES_ID, struct.pack('=I', record) + b''.join(records))


@pytest.mark.unit
@pytest.mark.covers('design §14.2 defaults')
def test_without_a_chunk_the_built_in_values_hold(host):
    assert host.settings_read('defaults', None) == {'udf_Latency': 2, 'udf_TopRate': 384000}
    assert host.settings_read('device', None) == DEVICE_DEFAULTS


@pytest.mark.unit
@pytest.mark.covers('design §14.2')
def test_a_chunk_is_its_struct_as_it_is_in_memory_and_reads_back(host):
    written = host.settings_write('defaults', udf_Latency=3, udf_TopRate=96000)
    assert written == chunk(DEFAULTS_ID, struct.pack('=IB3x', 96000, 3)), 'the padding written as 0'
    assert host.settings_read('defaults', written) == {'udf_Latency': 3, 'udf_TopRate': 96000}
    fields = dict(DEVICE_DEFAULTS, usg_Latency=1, usg_TopRate=48000, usg_Clock=[40, 2] + [0] * 14,
                  usg_ForcedOn=1 << 9, usg_ForcedOff=1 << 11, usg_RequestPause=3, usg_InterfacePause=0, usg_Unit=2)
    assert host.settings_read('device', host.settings_write('device', **fields)) == fields


@pytest.mark.unit
@pytest.mark.covers('design §14.2 append-only')
def test_a_shorter_older_chunk_gives_defaults_for_what_it_lacks(host):
    """An older class's struct ends where one of today's fields starts: the fields from there keep their
    defaults."""
    full = host.settings_write('device', usg_Latency=1, usg_TopRate=48000, usg_Unit=2)
    stored = host.settings_read('device', full)
    layout = host.settings_layout('device')
    for name, end, _ in layout + [('the whole struct', len(full) - 8, 0)]:
        read = host.settings_read('device', chunk(DEVICE_ID, full[8:8 + end]))
        for field, offset, size in layout:
            expected = stored[field] if offset + size <= end else DEVICE_DEFAULTS[field]
            assert read[field] == expected, (name, field)


@pytest.mark.unit
@pytest.mark.covers('design §14.2 append-only')
def test_a_longer_newer_chunk_keeps_its_known_fields(host):
    full = host.settings_write('defaults', udf_Latency=1, udf_TopRate=192000)
    newer = chunk(DEFAULTS_ID, full[8:] + b'\x99\x99\x99\x99')
    assert host.settings_read('defaults', newer) == {'udf_Latency': 1, 'udf_TopRate': 192000}


@pytest.mark.unit
@pytest.mark.covers('design §14.2')
def test_a_chunk_with_another_id_a_length_past_its_end_or_no_header_is_safe(host):
    full = host.settings_write('defaults', udf_Latency=1, udf_TopRate=48000)
    assert host.settings_read('defaults', chunk(DEVICE_ID, full[8:])) == {'udf_Latency': 2, 'udf_TopRate': 384000}
    lying = struct.pack('=II', DEFAULTS_ID, 1000) + full[8:]
    assert host.settings_read('defaults', lying, length=12) == {'udf_Latency': 2, 'udf_TopRate': 48000}, \
        'the stored bytes, not what the length claims'
    assert host.settings_read('defaults', full[:6]) == {'udf_Latency': 2, 'udf_TopRate': 384000}


@pytest.mark.unit
@pytest.mark.covers('design §14.2 UA2V')
def test_control_values_round_trip(host):
    records = [(10, 2, 0, -1536, 0), (10, 1, 3, 1, 0), (11, 2, 1, 0, 0), (12, 6, 0, -4, 15)]
    assert host.values_read(host.values_write(records)) == records


@pytest.mark.unit
@pytest.mark.covers('design §14.2 UA2V')
def test_a_record_is_the_struct_as_it_is_in_memory(host):
    written = host.values_write([(12, 6, 0, -4, 15)])
    assert written == values_chunk(struct.calcsize(VALUE), [struct.pack(VALUE, -4, 0, 12, 6, 15)])


@pytest.mark.unit
@pytest.mark.covers('design §14.2 UA2V append-only')
def test_value_records_of_a_newer_longer_layout_are_read(host):
    records = [struct.pack(VALUE, -1536, 0, 10, 2, 0) + b'\xaa\xbb', struct.pack(VALUE, 1, 1, 11, 1, 20) + b'\xaa\xbb']
    assert host.values_read(values_chunk(14, records)) == [(10, 2, 0, -1536, 0), (11, 1, 1, 1, 20)]


@pytest.mark.unit
@pytest.mark.covers('design §14.2 unknown values')
def test_a_latency_this_class_does_not_know_reads_as_the_default(host):
    assert host.settings_read('device', host.settings_write('device', usg_Latency=7))['usg_Latency'] == 0
    for stored in (0, 9):
        assert host.settings_read('defaults', host.settings_write('defaults', udf_Latency=stored))['udf_Latency'] == 2


@pytest.mark.unit
@pytest.mark.covers('design §14.2 UA2V append-only')
def test_value_records_of_an_older_shorter_layout_read_what_they_hold(host):
    assert host.values_read(values_chunk(6, [struct.pack('=iH', 3, 1)])) == [(0, 0, 1, 3, 0)], \
        'no entity and no kind: none, which apply skips'


@pytest.mark.unit
@pytest.mark.covers('design §14.2 UA2V append-only', 'design §14.7 equalizer')
def test_a_value_record_from_before_the_band_reads_as_the_control_s_own_value(host):
    """The record before 2026-12-02: value, channel, entity and kind, eight bytes."""
    assert host.values_read(values_chunk(8, [struct.pack('=iHBB', -4, 0, 10, 6)])) == [(10, 6, 0, -4, 0)]


@pytest.mark.unit
@pytest.mark.covers('design §14.2 UA2V')
@pytest.mark.parametrize('record', [0, 0xfffffffc], ids=['0', 'past the chunk, wrapping 32 bits'])
def test_a_record_size_of_0_or_past_the_chunk_reads_no_records(host, record):
    assert host.values_read(values_chunk(record, [bytes(24)])) == []


@pytest.mark.unit
@pytest.mark.covers('design §14.2 UA2V')
def test_more_records_than_room_read_only_what_fits(host):
    records = [(10, 2, channel, channel) for channel in range(HOST_VALUES_MAX + 6)]
    data = [struct.pack('=iHBB', value, channel, entity, kind) for entity, kind, channel, value in records]
    assert host.values_read(values_chunk(8, data)) == [record + (0,) for record in records[:HOST_VALUES_MAX]]

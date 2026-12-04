"""The quirk table and its lookup (design §13): product over vendor, string prefixes, forced fixes."""
import re

import pytest

UACQ = {name: 1 << bit for bit, name in enumerate([
    'ignore control errors', 'no selector writes', 'clock fixed', 'slow clock switch', '48 kHz only',
    'rate pairs per alternate', 'legacy order', 'valid alternates', 'partner search',
    'prefer implicit feedback', 'never implicit', 'playback first', 'frame-jump feedback',
    'skip first feedback', 'no pitch', 'full re-setup', 'never alternate 0', 'first request delay',
    'no suspend', 'no rate read-back', 'sync types as adaptive'])}


def pause(text, which):
    return int(re.search(rf'{which} pause (\d+) ms', text).group(1))


@pytest.mark.unit
@pytest.mark.covers('design §13.1')
def test_a_device_without_a_row_gets_no_quirk(host):
    text = host.quirks(0x1234, 0x5678)
    assert 'quirk' not in text.replace('quirks', '')
    assert pause(text, 'request') == 0 and pause(text, 'interface') == 0


@pytest.mark.unit
@pytest.mark.covers('design §13.1', 'behaviour §3 pacing')
def test_a_device_row_replaces_its_vendor_row(host):
    assert pause(host.quirks(0x046d, 0x0825), 'request') == 2
    assert pause(host.quirks(0x046d, 0x0af7), 'request') == 0


@pytest.mark.unit
@pytest.mark.covers('design §13.1', 'UACQ_NO_SELECTOR_WRITE', 'UACQ_ALT_RATE_PAIRS', 'behaviour §15 Focusrite')
def test_the_manufacturer_prefix_decides_a_vendor_rule(host):
    focusrite = host.quirks(0x1235, 0x8211, 'Focusrite')
    assert 'quirk no selector writes: table' in focusrite
    assert 'quirk rate pairs per alternate: table' in focusrite
    assert 'quirk' not in host.quirks(0x1235, 0x8211, 'MV-SILICON Ltd.')
    assert 'quirk no selector writes' in host.quirks(0x1235, 0x8211, None)


@pytest.mark.unit
@pytest.mark.covers('behaviour §8 SET_INTERFACE pause')
def test_a_product_row_with_a_prefix_needs_the_prefix(host):
    assert pause(host.quirks(0x05ac, 0x110b, 'JKY Technology Co.'), 'interface') == 50
    assert pause(host.quirks(0x05ac, 0x110b, 'Apple Inc.'), 'interface') == 0


@pytest.mark.unit
@pytest.mark.covers('design §14.3')
def test_forced_bits_go_on_top_and_say_where_they_came_from(host):
    text = host.quirks(0x1397, 0x0508, 'BEHRINGER', forced_on=UACQ['prefer implicit feedback'],
                       forced_off=UACQ['playback first'])
    assert 'quirk partner search: table' in text
    assert 'quirk prefer implicit feedback: forced on' in text
    assert 'quirk playback first: forced off' in text


@pytest.mark.unit
@pytest.mark.covers('design §14.3')
def test_a_bit_forced_both_ways_ends_up_on(host):
    bit = UACQ['no pitch']
    assert 'quirk no pitch: forced on' in host.quirks(0x1234, 0x5678, forced_on=bit, forced_off=bit)


@pytest.mark.unit
@pytest.mark.covers('design §14.3')
def test_forced_pauses_replace_the_table_ones(host):
    text = host.quirks(0x0644, 0x8000, request_pause=3, interface_pause=0)
    assert pause(text, 'request') == 3 and pause(text, 'interface') == 0
    text = host.quirks(0x0644, 0x8000)
    assert pause(text, 'request') == 20 and pause(text, 'interface') == 50


@pytest.mark.unit
@pytest.mark.covers('design §13.1')
def test_every_row_is_reachable_and_found_for_its_own_device(host):
    rows = host.quirk_table()
    keys = [(vendor, product, prefix) for vendor, product, _, prefix in rows]
    assert len(keys) == len(set(keys)), 'two rows with one key: the second is never found'
    for vendor, product, bits, prefix in rows:
        text = host.quirks(vendor, 0x10000 - 1 if product is None else product, prefix or None)
        found = sum(mask for name, mask in UACQ.items() if f'quirk {name}: table' in text)
        if product is not None or not any(v == vendor and p == 0xffff for v, p, _, _ in rows):
            assert found == bits, f'{vendor:04x}:{product}: {text}'


@pytest.mark.unit
@pytest.mark.covers('behaviour §15 Behringer')
def test_the_umc204hd_has_the_behringer_umc_rule(host):
    text = host.quirks(0x1397, 0x0508, 'BEHRINGER')
    assert 'quirk partner search: table' in text and 'quirk playback first: table' in text
    assert 'quirk prefer implicit feedback' not in text


@pytest.mark.unit
@pytest.mark.covers('behaviour §10 control fixes', 'behaviour §8 request pause', 'design §13.1')
@pytest.mark.parametrize('vendor, product, request_pause, fixes', [
    (0x047f, 0xc010, 20, 2),                # Plantronics GameCom 780: its vendor's pause beside its fixes
    (0x046d, 0x09a4, 2, 1), (0x046d, 0x081b, 2, 1), (0x046d, 0x0826, 2, 1), (0x046d, 0x0a8f, 2, 1),   # Logitech
    (0x27ac, 0x1000, 0, 1), (0x0bda, 0x4014, 0, 7)])
def test_a_device_row_for_control_fixes_keeps_what_its_vendor_row_gives(host, vendor, product, request_pause, fixes):
    """A device's own row replaces its vendor's, so a row added for a control fix repeats the vendor's pause."""
    text = host.quirks(vendor, product)
    assert pause(text, 'request') == request_pause
    assert int(re.search(r'control fixes (\d+)', text).group(1)) == fixes


PREFIXES = {(0x05ac, 0x110b): 'JKY Technology'}

# Product rows that deliberately lack what their vendor's row gives (behaviour §3, §5, §15)
VENDOR_EXCEPTIONS = {
    (0x045e, 0x070f),                       # MS LifeChat LX-3000: its rate can be read back
    (0x046d, 0x0af7),                       # Logitech: no pause
    (0x0644, 0x805f),                       # TEAC Model 12: no pauses
    (0x07fd, 0x000b),                       # MOTU M Series rev 2: no rate check, 1 ms pause only
    *[(0x1235, product) for product in (0x8006, 0x800a, 0x800c, 0x8016, 0x801c)],   # Focusrite 1st Gen
}


@pytest.mark.unit
@pytest.mark.covers('design §13.1')
def test_a_product_row_carries_its_vendor_rows_bits_and_pauses_or_is_a_named_exception(host):
    """A device's own row replaces its vendor's, so a row added for one fix must repeat the vendor's."""
    rows = host.quirk_table()
    exceptions = set()
    for vendor, bits in [(v, b) for v, p, b, prefix in rows if p is None and not prefix]:
        whole = host.quirks(vendor, 0xffff)
        for _, product, own, _ in [row for row in rows if row[0] == vendor and row[1] is not None]:
            text = host.quirks(vendor, product, PREFIXES.get((vendor, product)))
            kept = (own & bits) == bits and all(
                pause(text, which) == pause(whole, which) for which in ('request', 'interface') if pause(whole, which))
            if not kept:
                exceptions.add((vendor, product))
    assert exceptions == VENDOR_EXCEPTIONS


BEHAVIOUR = __import__('pathlib').Path(__file__).resolve().parents[4] / 'docs/usbaudio2/device-behaviour.md'
DEVICE_ID = re.compile(r'\b([0-9a-f]{4}):([0-9a-f]{4})\b')


def listed(title):
    """The device IDs behaviour §15 lists under a bold title, up to the next bold title or "Whole vendors"."""
    section = BEHAVIOUR.read_text(encoding='utf-8').split('## 15. Complete lists')[1].split('\n## ')[0]
    body = section.split(f'**{title}**')[1]
    body = re.split(r'\n\*\*|\nWhole vendors', body)[0]
    return sorted({(int(vendor, 16), int(product, 16)) for vendor, product in DEVICE_ID.findall(body)})


def fixes(text):
    return int(re.search(r'control fixes (\d+)', text).group(1))


LISTS = [
    ('[1] No rate read-back', 30, lambda text: 'quirk no rate read-back: table' in text),
    ('50 ms after SET_INTERFACE', 12, lambda text: pause(text, 'interface') == 50),
    ('Full re-setup on every playback restart', 5, lambda text: 'quirk full re-setup: table' in text),
    ('Control errors tolerated', 9, lambda text: 'quirk ignore control errors: table' in text),
    ('GET_CUR returns a constant', 7, lambda text: fixes(text) >= 1),
    ('Lowest value is mute, playback', 16, lambda text: fixes(text) >= 1),
    ('Lowest value is mute, capture', 4, lambda text: fixes(text) >= 1),
]


@pytest.mark.unit
@pytest.mark.covers('behaviour §15', 'design §13.1')
@pytest.mark.parametrize('title, count, has', LISTS, ids=[title for title, _, _ in LISTS])
def test_every_device_of_a_complete_list_has_its_fix_in_the_table(host, title, count, has):
    devices = listed(title)
    assert len(devices) == count, 'the list changed: check the table and this count'
    missing = [f'{vendor:04x}:{product:04x}' for vendor, product in devices
               if not has(host.quirks(vendor, product, PREFIXES.get((vendor, product))))]
    assert missing == []


@pytest.mark.unit
@pytest.mark.covers('behaviour §15 full re-setup', 'behaviour §8 SET_INTERFACE pause')
def test_the_headsets_that_pause_after_set_interface_are_set_up_in_full_at_every_restart(host):
    for vendor, product in listed('50 ms after SET_INTERFACE'):
        text = host.quirks(vendor, product, PREFIXES.get((vendor, product)))
        assert 'quirk full re-setup: table' in text, f'{vendor:04x}:{product:04x}'


@pytest.mark.unit
@pytest.mark.covers('behaviour §15 whole-vendor rules', 'UACQ_NO_RATE_READBACK', 'UACQ_SYNC_AS_ADAPTIVE')
def test_the_vendor_rules_for_rate_read_back_and_the_wrong_sync_types(host):
    for vendor in (0x045e, 0x047f, 0x1de7):
        assert 'quirk no rate read-back: table' in host.quirks(vendor, 0x7777), f'{vendor:04x}'
    assert 'quirk no rate read-back' not in host.quirks(0x045e, 0x070f)
    assert pause(host.quirks(0x0644, 0x805f), 'interface') == 0
    for vendor, product in ((0x047f, 0x0ca1), (0x077d, 0x07af)):
        assert 'quirk sync types as adaptive: table' in host.quirks(vendor, product)


@pytest.mark.unit
@pytest.mark.covers('behaviour §15 rate fixes', 'behaviour §15 control meanings')
@pytest.mark.parametrize('vendor, product, item', [
    (0x041e, 0x4064, 'rate rules 1'), (0x041e, 0x4068, 'rate rules 1'), (0x0b0e, 0x030b, 'rate rules 1'),
    (0x0b0e, 0x030c, 'rate rules 1'), (0x0ccd, 0x00b1, 'rate rules 1'), (0x0d8c, 0x0078, 'rate rules 1'),
    (0x0d8c, 0x0102, 'rate rules 1'), (0x0d8c, 0x0201, 'rate rules 1'), (0x041e, 0x3061, 'rate rules 1'),
    (0x041e, 0x3010, 'control fixes 3'), (0x041e, 0x3040, 'control fixes 2'), (0x06f8, 0xc000, 'control fixes 1'),
    (0x0a92, 0x0091, 'control fixes 5'), (0x2573, 0x0008, 'control fixes 5'), (0x0ccd, 0x0028, 'control fixes 1'),
    *[(0x1b1c, product, 'control fixes 2') for product in (*range(0x0a3d, 0x0a45), 0x0a6a, 0x0a6b)]])
def test_the_rate_rules_and_roles_are_on_their_devices(host, vendor, product, item):
    assert item + '\n' in host.quirks(vendor, product) + '\n'

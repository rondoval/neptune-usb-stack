"""The quirk table and its lookup (design §13): product over vendor, string prefixes, forced fixes."""
import re

import pytest

UACQ = {name: 1 << bit for bit, name in enumerate([
    'ignore control errors', 'no selector writes', 'clock fixed', 'slow clock switch', '48 kHz only',
    'rate pairs per alternate', 'legacy order', 'valid alternates', 'partner search',
    'prefer implicit feedback', 'never implicit', 'playback first', 'frame-jump feedback',
    'skip first feedback', 'no pitch', 'full re-setup', 'never alternate 0', 'first request delay',
    'no suspend'])}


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

"""psdHubClassScan(): which class gets a device, by the classes' binding priorities (UCCA_Priority).

Each test builds a device and the classes that matter to it, with the priorities the real classes give
(cdcacm and hubss 1, most classes 0, usbaudio2 -1, the fallbacks such as rndis and bootmouse -100, rawwrap -110),
and lets the library's own class scan offer it to them. Codes and vendor IDs are hex; a setting is
"<config>.<interface>.<alternate>".
"""
import textwrap

import pytest

pytestmark = pytest.mark.unit

# An RNDIS + ECM gadget (Linux g_ether, and phones): RNDIS in configuration 1, CDC ECM in configuration 2
RNDIS_ECM_GADGET = '''
    device 1d6b 0104
    config 1
    interface 0 0 e0 01 03
    interface 1 0 0a 00 00
    config 2
    interface 0 0 02 06 00
    interface 1 0 0a 00 00
    interface 1 1 0a 00 00
'''


def script(*parts):
    """A runner script from blocks of lines, with the scan at its end."""
    return ''.join(textwrap.dedent(part).strip() + '\n' for part in parts) + 'scan\n'


def test_cdc_ethernet_class_takes_a_gadget_before_rndis_takes_its_interface(scan):
    """cdceth takes a device that has a CDC Ethernet interface in any configuration, as a whole; on the gadget
    its priority, 0, puts it before rndis (-100), which would take the current configuration's RNDIS
    interface."""
    result = scan.run(script('''
        class rndis -100 interface e0 01 03
        class cdceth 0 holding 02 06 *
    ''', RNDIS_ECM_GADGET))
    assert result.bindings() == {'device': 'cdceth'}
    assert result.asked('rndis') == []


def test_interface_class_in_another_configuration_beats_a_lower_tier_one(scan):
    """A vendor-specific interface in the current configuration would go to rawwrap (-110); cdcacm (1) takes
    the ACM interface of configuration 2, so the scan switches there and binds that."""
    result = scan.run(script('''
        class rawwrap -110 interface ff * *
        class cdcacm 1 interface 02 02 01
        device 1234 5678
        config 1
        interface 0 0 ff 00 00
        config 2
        interface 0 0 02 02 01
        interface 1 0 0a 00 00
    '''))
    assert result.bindings() == {'2.0.0': 'cdcacm'}
    assert result.config_switches() == ['2']
    assert result.asked('rawwrap') == ['2.1.0 no']


def test_rndis_binds_the_gadget_without_a_cdc_ethernet_class(scan):
    """With cdceth not loaded, the RNDIS configuration is the one bound."""
    result = scan.run(script('''
        class rndis -100 interface e0 01 03
        class hid 0 interface 03 * *
    ''', RNDIS_ECM_GADGET))
    assert result.bindings() == {'1.0.0': 'rndis'}


def test_device_class_beats_a_lower_tier_interface_class(scan):
    """An ASIX dongle's vendor-specific interface would go to rawwrap (BindVendor); asixeth, a device class of
    higher priority, is asked for the device before rawwrap sees an interface, and is told to scan its ports."""
    result = scan.run(script('''
        class rawwrap -110 interface ff * *
        class asixeth 0 device 0b95
        device 0b95 7720
        config 1
        interface 0 0 ff ff 00
    '''))
    assert result.bindings() == {'device': 'asixeth'}
    assert result.asked('rawwrap') == []
    assert 'hubscan asixeth' in result.lines


def test_touchscreen_device_class_beats_the_boot_mouse_fallback(scan):
    """An eGalax touchscreen reports a boot mouse interface: without hid, egalaxtouch, a device class of
    priority 0, takes it before bootmouse (-100) is offered the interface."""
    result = scan.run(script('''
        class bootmouse -100 interface 03 01 02
        class egalaxtouch 0 device 0eef
        device 0eef 0001
        config 1
        interface 0 0 03 01 02
    '''))
    assert result.bindings() == {'device': 'egalaxtouch'}
    assert result.asked('bootmouse') == []


def test_within_a_tier_interfaces_come_before_the_device(scan):
    """hid and egalaxtouch share priority 0: hid, offered the interface first, binds it, and egalaxtouch is
    never asked for the device."""
    result = scan.run(script('''
        class egalaxtouch 0 device 0eef
        class hid 0 interface 03 * *
        device 0eef 0001
        config 1
        interface 0 0 03 01 02
    '''))
    assert result.bindings() == {'1.0.0': 'hid'}
    assert not result.asked_for_device('egalaxtouch')


def test_higher_tier_interface_class_beats_a_device_class(scan):
    """cdcacm (1) binds a serial adapter's ACM interface before pl2303 (0) could take the device."""
    result = scan.run(script('''
        class pl2303 0 device 067b
        class cdcacm 1 interface 02 02 01
        device 067b 23a3
        config 1
        interface 0 0 02 02 01
        interface 1 0 0a 00 00
    '''))
    assert result.bindings() == {'1.0.0': 'cdcacm'}
    assert not result.asked_for_device('pl2303')


def test_forced_interface_binding_comes_before_any_device_class(scan):
    """The user forced rawwrap on the ASIX dongle's interface: it binds, although asixeth has the higher
    priority, and asixeth is not asked for the device."""
    result = scan.run(script('''
        class rawwrap -110 interface ff * *
        class asixeth 0 device 0b95
        device 0b95 7720
        config 1
        interface 0 0 ff ff 00
        force 1.0.0 rawwrap
    '''))
    assert result.bindings() == {'1.0.0': 'rawwrap'}
    assert result.asked('asixeth') == []
    assert result.errors() == []


def test_forced_interface_in_another_configuration_is_switched_to(scan):
    """A forced interface binding in a configuration other than the current one: the scan switches to it, the
    class forced there binds it, and the other classes are offered only that configuration's other interface."""
    result = scan.run(script('''
        class rndis -100 interface e0 01 03
        class ecm 0 interface 02 06 *
        force 1.0.0 rndis
    ''', RNDIS_ECM_GADGET, 'current 2'))
    assert result.bindings() == {'1.0.0': 'rndis'}
    assert result.config_switches() == ['1']
    assert result.asked('ecm') == ['1.1.0 no']


def test_forced_device_class_that_binds_interfaces_is_the_only_one_offered_them(scan):
    """The user forced cdcacm on the device: it takes no device binding, binds its interface instead, and hid,
    which would take any interface, is offered none."""
    result = scan.run(script('''
        class cdcacm 1 interface 02 02 01
        class hid 0 interface * * *
        device 1234 5678
        config 1
        interface 0 0 02 02 01
        interface 1 0 0a 00 00
        force device cdcacm
    '''))
    assert result.bindings() == {'1.0.0': 'cdcacm'}
    assert result.asked('hid') == []
    assert result.errors() == []


def test_forced_device_class_that_binds_nothing_is_reported(scan):
    """A class forced on the device that takes neither the device nor an interface of it: no other class gets
    the device, and the failure is reported once."""
    result = scan.run(script('''
        class broken 0 none
        class hid 0 interface * * *
        device 1234 5678
        config 1
        interface 0 0 03 01 02
        force device broken
    '''))
    assert result.bindings() == {}
    assert result.asked('hid') == []
    assert result.errors() == ['Forced device binding of 1234:5678 to broken failed.']


def test_a_bound_interface_keeps_its_configuration(scan):
    """With an interface of configuration 2 bound, a new class is offered only that configuration's other
    interfaces, and the configuration is not switched."""
    result = scan.run(script('''
        class ecm 0 interface 02 06 *
        class vendor 0 interface ff 00 00
        device 1234 5678
        config 1
        interface 0 0 ff 00 00
        config 2
        interface 0 0 02 06 00
        interface 1 0 ff 00 00
        current 2
        bound 2.0.0 ecm
    '''))
    assert result.bindings() == {'2.0.0': 'ecm', '2.1.0': 'vendor'}
    assert result.config_switches() == []
    assert result.asked('vendor') == ['2.1.0 yes']


def test_a_single_configuration_is_never_switched(scan):
    """A device of one configuration that no class takes: every tier is offered it, and the scan sends no
    SET_CONFIGURATION."""
    result = scan.run(script('''
        class cdcacm 1 interface 02 02 01
        class hid 0 interface 03 * *
        class rawwrap -110 none
        device 1234 5678
        config 1
        interface 0 0 ff 00 00
    '''))
    assert result.bindings() == {}
    assert result.config_switches() == []
    assert result.asked('rawwrap') == ['1.0.0 no', 'device no']


def test_configuration_switches_stay_within_one_per_tier(scan):
    """A device of two configurations that no class takes: each of the three tiers switches the configuration
    at most once, starting with the one the last tier left."""
    result = scan.run(script('''
        class cdcacm 1 interface 02 02 01
        class hid 0 interface 03 * *
        class rawwrap -110 none
        device 1234 5678
        config 1
        interface 0 0 ff 00 00
        config 2
        interface 0 0 ff 01 00
    '''))
    assert result.bindings() == {}
    assert len(result.config_switches()) <= 3


def test_a_configuration_the_device_refuses_is_asked_for_once(scan):
    """The device refuses configuration 2: the scan asks for it once, and the later tiers leave it out."""
    result = scan.run(script('''
        class cdcacm 1 interface 02 02 01
        class hid 0 interface 03 * *
        class rawwrap -110 none
        device 1234 5678
        config 1
        interface 0 0 ff 00 00
        config 2
        interface 0 0 ff 01 00
        refuse config 2
    '''))
    assert result.config_switches() == ['2 refused']
    assert result.asked('rawwrap') == ['1.0.0 no', 'device no']


def test_an_alternate_the_device_refuses_is_skipped_for_the_next(scan):
    """A class accepts alternate 1 of an interface, but the device stays at alternate 0: the class lets go,
    and the next alternate it accepts is switched to and bound."""
    result = scan.run(script('''
        class vendor 0 interface ff 01 00
        device 1234 5678
        config 1
        interface 0 0 ff 00 00
        interface 0 1 ff 01 00
        interface 0 2 ff 01 00
        refuse setting 1.0.1
    '''))
    assert result.bindings() == {'1.0.2': 'vendor'}
    assert 'release vendor 1.0.1' in result.lines
    assert [line for line in result.lines if line.startswith('setif ')] == ['setif 0 1 refused', 'setif 0 2']


def test_an_audio_interface_keeps_its_classes(scan):
    """A USB Audio 2.0 interface with MIDI and a firmware updater (the Behringer UMC204HD): usbaudio2 (-1)
    binds the audio control interface that usbaudio (0) declines, camdmidi the MIDI interface and dfu the
    updater, with no configuration or alternate switched."""
    result = scan.run(script('''
        class usbaudio 0 interface 01 01 00
        class camdmidi 0 interface 01 03 00
        class hid 0 interface 03 * *
        class usbaudio2 -1 interface 01 01 20
        class dfu -100 interface fe 01 01
        device 1397 0508
        config 1
        interface 0 0 01 01 20
        interface 1 0 01 02 20
        interface 1 1 01 02 20
        interface 2 0 01 02 20
        interface 2 1 01 02 20
        interface 3 0 01 03 00
        interface 4 0 fe 01 01
    '''))
    assert result.bindings() == {'1.0.0': 'usbaudio2', '1.3.0': 'camdmidi', '1.4.0': 'dfu'}
    assert result.config_switches() == []
    assert not any(line.startswith('setif ') for line in result.lines)

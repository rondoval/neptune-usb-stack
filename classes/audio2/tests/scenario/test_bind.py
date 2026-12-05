"""Binding on the simulated device (test-strategy §7): what a bind sends, records, publishes and gives back,
and how each failure on the way is undone."""
import pathlib
import re

import pytest

from harness import uacset as u

FIXTURES = pathlib.Path(__file__).resolve().parent.parent / 'fixtures'
UMC = (FIXTURES / 'umc204hd-fw1.12.uacset').read_text(encoding='latin-1')
NO_MEMORY, FAULT, NO_COMMAND, DYING, NO_VERSION = -2, -4, -5, -6, -1
FIRST_REQUEST_DELAY = 1 << 17
STEREO, HIFI, RECORD, PLAY = 0x01, 0x02, 0x08, 0x10


def stereo(**options):
    """The small stereo function with its clock's rates answered."""
    return u.text(u.stereo_function(), replies=u.clock_replies(9, [44100, 48000]), **options)


def mapped(report):
    """The AudioIDs the dump's port map lists."""
    return [int(line.split()[1], 16) for line in report.dump.items('port map') if line.strip().startswith('mode ')]


@pytest.fixture
def forced(host):
    """Force quirk bits for one test; cleared after it."""
    yield host.force
    host.force(0, 0)


@pytest.mark.scenario
@pytest.mark.covers('design §10.4', 'test-strategy §7 bind')
@pytest.mark.parametrize('fixture', sorted(FIXTURES.glob('*.uacset')), ids=lambda p: p.stem)
def test_every_fixture_binds_publishes_its_modes_and_gives_everything_back(host, fixture):
    report = host.bind(fixture.read_text(encoding='latin-1'))
    assert report.result == 0
    added = [mode[0] for mode in report.modes()]
    assert added == mapped(report)
    assert sorted(report.removed()) == sorted(added)
    assert report.clean(), report.released


@pytest.mark.scenario
@pytest.mark.covers('test-strategy §7 bind', 'design §12.1 no probes at bind')
@pytest.mark.parametrize('fixture', sorted(FIXTURES.glob('*.uacset')), ids=lambda p: p.stem)
def test_a_bind_sends_no_write_and_no_set_interface(host, fixture):
    """The one request a bind writes is a 1.0 volume's SET_RES, asking for its finest step: it changes how
    finely the control moves, never what is heard. A synch endpoint's period is told to the device port, not
    the device."""
    set_res = 0x04
    report = host.bind(fixture.read_text(encoding='latin-1'))
    assert {request.kind for request in report.requests} <= {'get', 'set', 'delay', 'period'}
    assert {request.request for request in report.requests if request.kind == 'set'} <= {set_res}


@pytest.mark.scenario
@pytest.mark.covers('design §7.2', 'design §11.2')
def test_the_umc204hd_publishes_two_full_duplex_stereo_modes_by_name(host):
    report = host.bind(UMC)
    assert report.modes() == [
        (0x0adc0000, STEREO | PLAY | RECORD, 'UMC204HD 192k: 16 bit stereo'),
        (0x0adc0001, STEREO | HIFI | PLAY | RECORD, 'UMC204HD 192k: HiFi stereo')]


@pytest.mark.scenario
@pytest.mark.covers('test-strategy §7 replay', 'design §5.3')
def test_the_captured_umc204hd_binds_from_its_replies_and_records_them(host):
    report = host.bind(UMC, descriptors=True)
    recorded = [line for line in report.sections['dump'].splitlines() if line.startswith('r ')]
    captured = [line for line in UMC.splitlines() if line.startswith('r ')]
    assert recorded and all(line in captured for line in recorded)
    # what the bind didn't ask: the one-pin selector's pin, and the feature units' controls (read at step 5)
    assert report.unused and all(entity in (0x28, 0x0a, 0x0b) for _, _, index in report.unused
                                 for entity in [index >> 8])
    assert (0x02, 0x0100, 0x2900) not in report.unused


@pytest.mark.scenario
@pytest.mark.covers('design §4.1 strings')
def test_a_bind_fetches_the_strings_the_model_names_and_no_others(host):
    report = host.bind(UMC, descriptors=True)
    indices = {int(line.split()[1], 16) for line in report.sections['dump'].splitlines() if line.startswith('s ')}
    assert {0x01, 0x03, 0x0d, 0x0e, 0x0f, 0x10, 0x11, 0x12} <= indices
    assert not indices & {0x0a, 0x0b, 0x0c, 0x13}


@pytest.mark.scenario
@pytest.mark.covers('design §10.4', 'arch rule 8', 'test-strategy §7 failure at each step')
@pytest.mark.parametrize('allocation', [1, 2, 3, 4], ids=['model', 'clock table', 'port map', 'control cache'])
def test_a_bind_out_of_memory_at_any_step_undoes_the_steps_done(host, allocation):
    report = host.bind(stereo(), fail_allocation=allocation)
    assert report.result == NO_MEMORY
    assert report.modes() == []
    assert any('not bound' in line and 'out of memory' in line for line in report.log)
    assert report.commands['state'] == 'gone'
    assert report.clean(), report.released


@pytest.mark.scenario
@pytest.mark.covers('design §10.4')
def test_a_bind_needs_six_allocations(host):
    """The model, the RANGE answers' scratch and the clock table built for the worst case (both freed once it is
    packed), the packed clock table, the port map and the control cache; the descriptor store is the binding's."""
    assert host.bind(stereo(), fail_allocation=7).result == 0
    assert host.bind(stereo(), fail_allocation=6).result == NO_MEMORY


@pytest.mark.scenario
@pytest.mark.covers('design §10.4', 'design §4.3')
def test_a_function_with_a_fault_is_declined(host):
    report = host.bind(u.text(u.stereo_function()[1:]))
    assert report.result == FAULT
    assert any('its function is not usable' in line for line in report.log)
    assert report.clean()


@pytest.mark.scenario
@pytest.mark.covers('design §3.1')
def test_the_glue_takes_the_protocols_the_version_table_has(host):
    """ADC 1.0's code is 0x00 and 2.0's 0x20; 0x30 is ADC 3.0's, which no version serves."""
    assert [protocol for protocol in range(0x100) if host.serves(protocol)] == [0x00, 0x20]


@pytest.mark.scenario
@pytest.mark.covers('design §3.1')
def test_an_interface_of_another_protocol_is_declined(host):
    report = host.bind(stereo(), protocol=0x30)
    assert report.result == NO_VERSION
    assert report.requests == []
    assert report.clean()


@pytest.mark.scenario
@pytest.mark.covers('design §10.4')
def test_without_ahi_the_binding_stays_with_no_modes(host):
    report = host.bind(stereo(), fail_ahi=True)
    assert report.result == 0
    assert report.modes() == []
    assert any('bound without AHI modes' in line and 'ahi.device could not be opened' in line for line in report.log)
    assert report.dump.items('states')[0] == 'binding ready'
    assert report.clean()


@pytest.mark.scenario
@pytest.mark.covers('design §10.4')
def test_a_mode_ahi_refuses_ends_the_list_and_the_rest_is_undone(host):
    report = host.bind(UMC, mode_limit=1)
    assert [mode[0] for mode in report.modes()] == [0x0adc0000]
    assert report.removed() == [0x0adc0000]
    assert any('AHI refused the mode UMC204HD 192k: HiFi stereo' in line for line in report.log)
    assert report.clean()


@pytest.mark.scenario
@pytest.mark.covers('arch §10.1', 'design §7.2')
def test_a_later_unit_carries_its_number_in_ids_and_names(host):
    modes = host.bind(UMC, unit=1).modes()
    assert [mode[0] for mode in modes] == [0x0adc1000, 0x0adc1001]
    assert modes[0][2] == 'UMC204HD 192k #2: 16 bit stereo'


@pytest.mark.scenario
@pytest.mark.covers('design §10.3', 'design §10.4', 'design §17.2 pattern 6')
def test_a_ready_binding_refuses_an_unknown_command_and_a_dying_one_a_control_list_but_not_its_dump(host):
    report = host.bind(stereo())
    assert int(report.commands['unknown']) == NO_COMMAND
    assert int(report.commands['dying']) == DYING
    assert int(report.commands['dying_dump']) > 0, 'a dying binding waiting for a close still serves its dump'
    assert report.commands['state'] == 'gone'


@pytest.mark.scenario
@pytest.mark.covers('behaviour §3 pacing', 'design §5.1')
def test_a_teac_device_pauses_after_every_request_at_bind(host):
    report = host.bind(stereo(vendor=0x0644, product=0x1234))
    gets = [index for index, request in enumerate(report.requests) if request.kind == 'get']
    assert gets
    for index in gets:
        assert report.requests[index + 1].kind == 'delay' and report.requests[index + 1].milliseconds == 20


@pytest.mark.scenario
@pytest.mark.covers('UACQ_FIRST_REQUEST_DELAY', 'behaviour §8 slow devices')
def test_the_motu_m_series_rev_1_waits_four_seconds_before_its_first_request(host):
    report = host.bind(stereo(vendor=0x07fd, product=0x0008))
    assert report.requests[0].kind == 'delay' and report.requests[0].milliseconds == 4000
    assert report.requests[1].kind == 'get' and report.requests[1].time == 4000


@pytest.mark.scenario
@pytest.mark.covers('design §14.3', 'UACQ_FIRST_REQUEST_DELAY')
def test_a_fix_the_settings_force_on_takes_effect_at_bind(host, forced):
    forced(FIRST_REQUEST_DELAY, 0)
    report = host.bind(stereo())
    assert report.requests[0].kind == 'delay' and report.requests[0].milliseconds == 4000
    assert 'quirk first request delay: forced on' in report.sections['dump']


@pytest.mark.scenario
@pytest.mark.covers('design §6.1', 'behaviour §5 RANGE failed')
def test_a_clock_whose_range_stalls_gives_no_modes(host):
    report = host.bind(stereo(), scenario='get 02 0100 0900 * !4')
    assert report.result == 0
    assert report.modes() == []
    assert report.clean()


def chained_selectors(count):
    """A function whose streaming terminals reach clock source 9 through @count one-pin clock selectors."""
    first = 20
    selectors = [u.clock_selector(first + i, [first + i + 1 if i + 1 < count else 9]) for i in range(count)]
    paths = [u.input_terminal(1, 0x0101, first, 2, config=0x3), u.feature_unit(2, 1, [0x0f, 0, 0]),
             u.output_terminal(3, 0x0301, 2, first),
             u.input_terminal(4, 0x0201, first, 2, config=0x3), u.feature_unit(5, 4, [0x0f, 0, 0]),
             u.output_terminal(6, 0x0101, 5, first)]
    return u.text(u.stereo_function(paths=paths, extra_ac=selectors), replies=u.clock_replies(9, [48000]))


@pytest.mark.scenario
@pytest.mark.covers('design §6.1 paths', 'UAC_MAX_PATH')
def test_a_clock_path_of_more_than_eight_selectors_gives_no_domain(host):
    """Eight selectors are recorded on a path; a ninth would go unrecorded, its chosen pin never written, so such
    a path gives the terminal no domain and its streams no modes, as a loop does."""
    assert host.bind(chained_selectors(8)).modes() != []
    assert host.bind(chained_selectors(9)).modes() == []


@pytest.mark.scenario
@pytest.mark.covers('design §6.1 the table kept')
@pytest.mark.parametrize('fail_at', [2, 3, 4])
def test_the_clock_table_kept_holds_the_rates_the_device_offers_and_no_more(host, fail_at):
    """The table is built for the worst case, 1,024 rates for each stream, then packed: what the binding keeps grows
    by four bytes for each rate the clock source offers. A failed allocation on the way unwinds cleanly."""
    def table_bytes(rates):
        text = u.text(u.stereo_function(), replies=u.clock_replies(9, rates))
        return int(re.search(r'table (\d+) bytes', host.dump(text)).group(1))
    assert table_bytes([44100, 48000, 96000]) - table_bytes([48000]) == 2 * 4
    assert table_bytes([48000]) < 1024, 'not the 8 KiB the worst case takes'
    report = host.bind(stereo(), fail_allocation=fail_at)
    assert report.result == NO_MEMORY and report.clean(), report.released


@pytest.mark.scenario
@pytest.mark.covers('test-strategy §7 scenario')
def test_a_scenario_line_that_does_not_read_is_refused(host):
    from harness.host import HostError
    with pytest.raises(HostError, match='scenario line 2'):
        host.bind(stereo(), scenario='# fine\nnonsense')

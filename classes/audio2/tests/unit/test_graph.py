"""The bounded graph walk (design §17.2, pattern 10; behaviour §2 graph walks)."""
import pytest

from harness import uacset as u


def graph(*extra):
    return u.text(u.stereo_function(extra_ac=list(extra)))


@pytest.mark.unit
@pytest.mark.covers('design §17.2 pattern 10')
def test_upstream_from_an_output_reaches_its_input_terminal(host):
    visits, end = host.walk(graph(), 3, 'upstream', 'fails')
    assert visits == [(0, 3), (3, 2), (2, 1)] and end == 'done'


@pytest.mark.unit
@pytest.mark.covers('design §17.2 pattern 10')
def test_downstream_from_an_input_reaches_its_outputs(host):
    visits, end = host.walk(graph(u.output_terminal(30, 0x0302, 1, 9)), 1, 'downstream', 'skips')
    assert [to for _, to in visits] == [1, 2, 3, 30] and end == 'done'


@pytest.mark.unit
@pytest.mark.covers('design §6.1 clock resolution')
def test_the_clock_walk_goes_through_selectors_and_multipliers(host):
    text = graph(u.clock_source(40), u.clock_multiplier(41, 40), u.clock_selector(42, [9, 41]),
                 u.output_terminal(43, 0x0301, 2, 42))
    visits, _ = host.walk(text, 43, 'clock', 'fails')
    assert [to for _, to in visits] == [43, 42, 9, 41, 40]
    visits, _ = host.walk(text, 43, 'clock', 'fails', pin=2)
    assert [to for _, to in visits] == [43, 42, 41, 40]


@pytest.mark.unit
@pytest.mark.covers('design §17.2 pattern 10')
def test_a_pin_past_a_selectors_pins_follows_nothing(host):
    text = graph(u.clock_source(40), u.clock_selector(42, [9, 40]), u.output_terminal(43, 0x0301, 2, 42))
    assert [to for _, to in host.walk(text, 43, 'clock', 'fails', pin=3)[0]] == [43, 42]


@pytest.mark.unit
@pytest.mark.covers('design §17.2 pattern 10')
@pytest.mark.parametrize('pin', [1, 2])
def test_a_downstream_walk_follows_every_edge_whatever_the_pin(host, pin):
    text = graph(u.selector_unit(20, [2]), u.output_terminal(21, 0x0301, 20, 9))
    assert 21 in [to for _, to in host.walk(text, 1, 'downstream', 'skips', pin=pin)[0]]


@pytest.mark.unit
@pytest.mark.covers('design §6.1 clock resolution')
def test_the_clock_walk_takes_a_rate_converters_input_clock_and_no_units_clock(host):
    text = graph(u.clock_source(40), u.rate_converter(50, 1, 40, 9))
    assert [to for _, to in host.walk(text, 50, 'clock', 'fails')[0]] == [50, 40]
    assert [to for _, to in host.walk(text, 2, 'clock', 'fails')[0]] == [2], 'a feature unit names no clock'


@pytest.mark.unit
@pytest.mark.covers('design §17.2 pattern 10')
def test_an_upstream_walk_finds_no_audio_into_a_clock(host):
    text = graph(u.clock_source(40), u.clock_selector(42, [9, 40]))
    assert [to for _, to in host.walk(text, 42, 'upstream', 'fails')[0]] == [42]


@pytest.mark.unit
@pytest.mark.covers('behaviour §2 graph walks: a loop fails a path', 'arch §2 graph walks acyclic and bounded')
def test_a_loop_fails_a_path_walk_and_is_skipped_by_a_collecting_one(host):
    text = graph(u.feature_unit(20, 21, [0]), u.feature_unit(21, 20, [0]), u.output_terminal(22, 0x0301, 20, 9))
    assert host.walk(text, 22, 'upstream', 'fails')[1] == 'loop'
    visits, end = host.walk(text, 22, 'upstream', 'skips')
    assert [to for _, to in visits] == [22, 20, 21] and end == 'done'


@pytest.mark.unit
@pytest.mark.covers('behaviour §2 graph walks', 'design §17.2 pattern 10')
def test_a_join_is_visited_once_and_is_no_loop(host):
    text = graph(u.selector_unit(20, [2, 2]), u.mixer_unit(21, [2, 20], 2, []), u.output_terminal(22, 0x0301, 21, 9))
    visits, end = host.walk(text, 22, 'upstream', 'fails')
    assert [to for _, to in visits].count(2) == 1 and end == 'done'


@pytest.mark.unit
@pytest.mark.covers('design §17.2 pattern 10')
def test_a_visitor_can_end_the_walk(host):
    visits, end = host.walk(graph(), 3, 'upstream', 'fails', stop_at=2)
    assert visits == [(0, 3), (3, 2)] and end == 'stopped'


@pytest.mark.unit
@pytest.mark.covers('design §17.2 pattern 10')
def test_edges_to_missing_entities_and_a_missing_start_walk_nothing(host):
    assert host.walk(graph(u.feature_unit(20, 77, [0])), 20, 'upstream', 'fails') == ([(0, 20)], 'done')
    assert host.walk(graph(), 99, 'upstream', 'fails') == ([], 'done')


@pytest.mark.unit
@pytest.mark.covers('behaviour §2 one 256-entry visited set bounds a walk')
def test_a_chain_of_every_id_is_walked_without_running_out_of_stack(host):
    chain = [u.feature_unit(i, i - 1, [0]) for i in range(10, 256)]
    chain[0] = u.feature_unit(10, 1, [0])
    visits, end = host.walk(graph(*chain), 255, 'upstream', 'fails')
    assert len(visits) == 255 - 10 + 1 + 1 and end == 'done'

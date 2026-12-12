# usbaudio2: traceability

Written by `harness/trace.py` (test-strategy §11): every item the suite must cover, with the tests that cover it.

**Uncovered: 0** of 117 items.

## arch rules

| Item | Tests |
|---|---|
| rule 1: layers with one direction | `unit/test_code_gates.py::test_every_host_file_says_whether_it_is_pure_or_ports`, `unit/test_code_gates.py::test_every_include_goes_down_the_layers` |
| rule 2: version in two seams | `scenario/test_bind.py::test_an_interface_of_another_protocol_is_declined`, `scenario/test_bind.py::test_the_glue_takes_the_protocols_the_version_table_has`, `scenario/test_bind10.py::test_a_1_0_headset_binds_as_one_duplex_pair` and 3 more |
| rule 3: pure, immutable model | `hw/test_full.py::test_the_forced_fix_is_in_force_after_the_next_bind`, `property/test_properties.py::test_rate_lists_are_sorted_unique_and_inside_the_caps`, `scenario/test_bind.py::test_a_clock_path_of_more_than_eight_selectors_gives_no_domain` and 62 more |
| rule 4: one owner per state | `scenario/test_bind.py::test_a_ready_binding_refuses_an_unknown_command_and_a_dying_one_a_control_list_but_not_its_dump`, `scenario/test_controls.py::test_a_level_on_each_channel_passes_over_a_read_only_one`, `scenario/test_controls.py::test_the_window_sets_a_user_row_and_is_refused_the_rows_others_own` and 6 more |
| rule 5: decide at open | `hw/test_smoke.py::test_a_packet_goes_every_microframe_with_the_rate_s_frames`, `hw/test_smoke.py::test_the_device_s_feedback_reads_as_the_rate_and_every_value_is_believed`, `hw/test_soak.py::test_an_hour_of_playback_stays_steady` and 22 more |
| rule 6: quirks are data | `hw/test_full.py::test_the_forced_fix_is_in_force_after_the_next_bind`, `scenario/test_bind.py::test_a_fix_the_settings_force_on_takes_effect_at_bind`, `scenario/test_controls.py::test_a_fix_for_every_entity_reaches_every_control_of_its_kind` and 17 more |
| rule 7: facts checked where they enter | `fuzz/test_fuzz.py::test_the_1_0_parser_survives_every_mutation_of_a_set`, `fuzz/test_fuzz.py::test_the_parser_survives_every_mutation_of_a_fixture`, `hw/test_smoke.py::test_the_device_s_feedback_reads_as_the_rate_and_every_value_is_believed` and 112 more |
| rule 8: teardown designed with setup | `hw/test_record.py::test_duplex_records_and_plays_on_one_clock`, `hw/test_smoke.py::test_each_mode_plays_at_48_khz_on_its_alternate_paced_by_the_feedback`, `hw/test_smoke.py::test_no_pair_is_open_once_the_program_freed_its_audio` and 40 more |
| rule 9: Half-Sync/Half-Async | `hw/test_loopback.py::test_a_recording_started_on_a_playing_stream_hears_the_tone_whole`, `hw/test_record.py::test_a_mode_that_only_plays_leaves_its_capture_endpoint_idle`, `hw/test_record.py::test_a_recording_gives_the_frames_its_time_promises` and 24 more |
| rule 10: the binding task as Active Object | `scenario/test_bind.py::test_a_ready_binding_refuses_an_unknown_command_and_a_dying_one_a_control_list_but_not_its_dump`, `scenario/test_controls.py::test_a_wait_is_kept_until_the_cache_moves`, `scenario/test_stream.py::test_a_pair_open_twice_is_refused_and_commands_without_an_open_pair_too` |
| rule 11: ports and adapters | `scenario/test_controls.py::test_a_wait_is_kept_until_the_cache_moves`, `unit/test_code_gates.py::test_every_host_file_says_whether_it_is_pure_or_ports`, `unit/test_code_gates.py::test_every_include_goes_down_the_layers` |

## kept rules

| Item | Tests |
|---|---|
| a mode's AHI entry goes before its object | `hw/test_smoke.py::test_the_class_lets_go_and_its_modes_leave_the_database`, `hw/test_smoke.py::test_the_modes_are_in_ahi_s_database`, `hw/test_soak.py::test_20_binds_and_releases_by_port_keep_no_more_memory_than_without_the_class` and 17 more |
| registering reserves no bandwidth; close returns to zero | `hw/test_record.py::test_duplex_records_and_plays_on_one_clock`, `hw/test_smoke.py::test_each_mode_plays_at_48_khz_on_its_alternate_paced_by_the_feedback`, `hw/test_smoke.py::test_no_pair_is_open_once_the_program_freed_its_audio` and 19 more |
| hooks neither block nor mix | `hw/test_full.py::test_the_hifi_mode_plays_paced_by_the_capture_stream`, `hw/test_loopback.py::test_a_recording_started_on_a_playing_stream_hears_the_tone_whole`, `hw/test_record.py::test_a_mode_that_only_plays_leaves_its_capture_endpoint_idle` and 65 more |
| there is always a clock | `hw/test_hands.py::test_the_user_takes_the_device_away_while_a_program_plays`, `hw/test_unplug.py::test_unplug_by_port_while_playing_lets_the_program_play_into_silence`, `hw/test_unplug.py::test_unplug_by_port_while_recording_gives_silent_blocks_to_the_end` and 16 more |
| release waits for AHI | `hw/test_smoke.py::test_the_class_lets_go_and_its_modes_leave_the_database`, `hw/test_soak.py::test_20_binds_and_releases_by_port_keep_no_more_memory_than_without_the_class`, `hw/test_unplug.py::test_a_release_while_a_program_plays_waits_for_its_close` and 15 more |
| no suspend while a stream runs | `hw/test_unplug.py::test_suspend_is_refused_while_playing_and_a_resume_writes_the_controls_back`, `scenario/test_controls.py::test_a_resume_writes_a_mixer_s_crosspoints_with_the_channels_as_it_has_no_master`, `scenario/test_controls.py::test_a_resume_writes_the_cache_back_channels_first_and_masters_last` and 7 more |
| levels in dB along the master cascade | `hw/test_controls.py::test_ahi_s_output_volume_goes_on_the_master_and_level_0_mutes`, `hw/test_loopback.py::test_output_volume_steps_land_on_their_levels`, `scenario/test_controls.py::test_a_level_on_each_channel_passes_over_a_read_only_one` and 20 more |
| outputs switch by branch mutes | `scenario/test_controls.py::test_a_branch_mute_on_each_channel_is_set_on_each`, `scenario/test_controls.py::test_choosing_an_output_switches_the_branch_mutes`, `unit/test_portmap.py::test_a_branch_mute_on_each_channel_gives_every_channel_to_the_class` and 2 more |
| indices from AHI checked | `unit/test_attr.py::test_an_index_beyond_the_count_gets_no_answer` |
| graph walks acyclic and bounded | `property/test_properties.py::test_rate_lists_are_sorted_unique_and_inside_the_caps`, `scenario/test_bind.py::test_a_clock_path_of_more_than_eight_selectors_gives_no_domain`, `scenario/test_bind.py::test_a_clock_whose_range_stalls_gives_no_modes` and 9 more |

## device facts (design §13.3)

| Item | Tests |
|---|---|
| Flow 8: capture transfers in error push nominal counts | `scenario/test_stream.py::test_an_implicit_partner_s_empty_intervals_count_as_nominal`, `scenario/test_stream.py::test_an_implicit_partner_s_failed_intervals_count_as_nominal` |
| TEAC: re-select after a rate-family change, by the 2.0 order | `scenario/test_bind10.py::test_a_pair_opens_alternate_first_then_tells_both_endpoints_the_rate`, `scenario/test_stream.py::test_an_explicit_pair_opens_clock_first_then_its_alternate_and_both_endpoints`, `unit/test_quirks.py::test_a_product_row_with_a_prefix_needs_the_prefix` and 1 more |
| MaxPacketsOnly ignored | `sim/test_sync_bus.py::test_max_packets_only_is_ignored_on_playback` |
| capture asks for the full payload | `unit/test_capture_ring.py::test_a_ring_sized_as_the_stream_service_sizes_it_takes_full_payload_intervals` |
| an underrun never stops the transport | `sim/test_bus.py::test_an_underrun_never_stops_the_transport` |
| capture packets that end mid-frame | `unit/test_capture_ring.py::test_packets_that_end_mid_frame_and_frames_across_the_end_come_out_whole` |
| no stream set-up at bind (Focusrite, Sennheiser) | `unit/test_parse20.py::test_focusrite_takes_the_top_rate_from_a_ten_byte_format_descriptor`, `unit/test_parse20.py::test_focusrite_without_the_descriptor_takes_pairs_by_alternate_number`, `unit/test_quirks.py::test_the_manufacturer_prefix_decides_a_vendor_rule` |
| the NuForce IAD after the AudioControl interface | `unit/test_parse20.py::test_an_association_on_the_next_interface_is_accepted` |

## quirk bits

| Item | Tests |
|---|---|
| UACQ_IGNORE_CTRL_ERRORS | `unit/test_codec.py::test_with_ignore_control_errors_a_failed_write_counts_as_done`, `unit/test_codec10.py::test_with_ignore_control_errors_a_failed_write_counts_as_done`, `unit/test_codec10.py::test_with_ignore_control_errors_no_finer_step_is_asked_for` |
| UACQ_NO_SELECTOR_WRITE | `unit/test_quirks.py::test_the_manufacturer_prefix_decides_a_vendor_rule` |
| UACQ_CLOCK_FIXED | `scenario/test_bind10.py::test_with_clock_fixed_no_endpoint_is_told_the_rate`, `scenario/test_stream.py::test_a_fixed_clock_gets_no_rate_request` |
| UACQ_SLOW_CLOCK | `scenario/test_stream.py::test_a_slow_clock_is_polled_until_valid`, `scenario/test_stream.py::test_a_slow_clock_whose_validity_read_fails_is_not_polled` |
| UACQ_RATE_48K_ONLY | `scenario/test_controls.py::test_with_48_khz_only_the_clock_s_range_isn_t_asked_and_48_khz_is_all_it_offers` |
| UACQ_ALT_RATE_PAIRS | `unit/test_parse20.py::test_focusrite_takes_the_top_rate_from_a_ten_byte_format_descriptor`, `unit/test_parse20.py::test_focusrite_without_the_descriptor_takes_pairs_by_alternate_number`, `unit/test_quirks.py::test_the_manufacturer_prefix_decides_a_vendor_rule` |
| UACQ_LEGACY_ORDER | `scenario/test_stream.py::test_a_device_with_the_legacy_order_selects_its_alternate_before_the_clock`, `unit/test_parse20.py::test_the_legacy_order_quirk_opens_alternate_first` |
| UACQ_VALID_ALTS | `scenario/test_stream.py::test_valid_alternates_are_read_after_the_rate_and_the_invalid_ones_left_out`, `scenario/test_stream.py::test_with_valid_alternates_a_re_setup_keeps_the_plan_and_the_rings` |
| UACQ_PARTNER_SEARCH | `unit/test_plan.py::test_the_partner_search_finds_an_asynchronous_capture_next_door`, `unit/test_plan_quirks.py::test_the_partner_search_also_looks_one_interface_down` |
| UACQ_PREFER_IMPLICIT | `hw/test_full.py::test_the_forced_fix_is_in_force_after_the_next_bind`, `hw/test_full.py::test_the_hifi_mode_plays_paced_by_the_capture_stream`, `sim/test_bus.py::test_implicit_feedback_forced_on_the_umc204hd_hifi_mode` and 2 more |
| UACQ_NEVER_IMPLICIT | `unit/test_plan_quirks.py::test_never_implicit_turns_the_generic_rule_off` |
| UACQ_PLAYBACK_FIRST | `hw/test_full.py::test_the_hifi_mode_plays_paced_by_the_capture_stream`, `scenario/test_stream.py::test_an_implicit_pair_opens_both_interfaces_and_starts_playback_first`, `sim/test_bus.py::test_implicit_feedback_with_the_partner_started_after_the_playback` |
| UACQ_FB_FRAME_JUMP | `unit/test_pacer.py::test_frame_jump_feedback_is_corrected_by_0xf000_and_not_shifted` |
| UACQ_FB_SKIP_FIRST | `unit/test_pacer.py::test_skip_first_ignores_the_first_four_transfers` |
| UACQ_NO_PITCH | `scenario/test_stream.py::test_pitch_is_enabled_before_the_clock_unless_the_quirk_says_no` |
| UACQ_FULL_RESETUP | `scenario/test_stream.py::test_a_re_setup_that_fails_leaves_nothing_held_and_close_undoes_only_what_is_left`, `scenario/test_stream.py::test_a_start_after_a_failed_re_setup_tries_the_re_setup_again`, `scenario/test_stream.py::test_with_full_re_setup_a_restart_sets_the_stream_up_again` and 2 more |
| UACQ_NEVER_ALT0 | `scenario/test_stream.py::test_never_alternate_0_leaves_the_alternate_at_close` |
| UACQ_FIRST_REQUEST_DELAY | `scenario/test_bind.py::test_a_fix_the_settings_force_on_takes_effect_at_bind`, `scenario/test_bind.py::test_the_motu_m_series_rev_1_waits_four_seconds_before_its_first_request` |
| UACQ_NO_SUSPEND | `scenario/test_suspend.py::test_the_quirk_no_suspend_refuses_always` |
| UACQ_NO_RATE_READBACK | `scenario/test_bind10.py::test_with_no_rate_read_back_the_rate_is_set_and_never_read`, `unit/test_quirks.py::test_the_vendor_rules_for_rate_read_back_and_the_wrong_sync_types` |
| UACQ_SYNC_AS_ADAPTIVE | `scenario/test_bind10.py::test_with_sync_as_adaptive_playback_runs_at_the_nominal_rate_without_its_synch_endpoint`, `unit/test_quirks.py::test_the_vendor_rules_for_rate_read_back_and_the_wrong_sync_types` |

## quirk fields

| Item | Tests |
|---|---|
| uqe_Manufacturer | `scenario/test_controls.py::test_a_fix_for_every_entity_reaches_every_control_of_its_kind`, `unit/test_quirks.py::test_a_device_row_for_control_fixes_keeps_what_its_vendor_row_gives`, `unit/test_quirks.py::test_a_device_row_replaces_its_vendor_row` and 5 more |
| uqe_RateLimits | `unit/test_parse20.py::test_presonus_rate_limits_go_on_each_alternate`, `unit/test_plan_quirks.py::test_rate_limits_keep_an_alternate_from_other_rates` |
| uqe_ControlFixes | `scenario/test_controls.py::test_a_constant_cur_serves_the_last_write_and_a_value_goes_at_bind`, `scenario/test_controls.py::test_a_control_left_alone_is_neither_read_nor_written`, `scenario/test_controls.py::test_a_fixed_range_replaces_the_device_s_and_its_lowest_can_mute` and 11 more |
| uqe_StatusRemaps | `scenario/test_status.py::test_a_board_that_reports_from_the_wrong_ids_is_remapped` |
| uqe_Product | `scenario/test_controls.py::test_a_fix_for_every_entity_reaches_every_control_of_its_kind`, `unit/test_quirks.py::test_a_device_row_for_control_fixes_keeps_what_its_vendor_row_gives`, `unit/test_quirks.py::test_a_device_row_replaces_its_vendor_row` and 5 more |
| uqe_Bits | `hw/test_full.py::test_the_forced_fix_is_in_force_after_the_next_bind`, `hw/test_full.py::test_the_hifi_mode_plays_paced_by_the_capture_stream`, `scenario/test_bind.py::test_a_fix_the_settings_force_on_takes_effect_at_bind` and 36 more |
| uqe_SkipInterfaces | `unit/test_parse10.py::test_the_quirk_skip_mask_leaves_a_listed_1_0_interface_out`, `unit/test_parse20.py::test_the_quirk_skip_mask_leaves_an_interface_out` |
| uqe_Vendor | `scenario/test_controls.py::test_a_fix_for_every_entity_reaches_every_control_of_its_kind`, `unit/test_quirks.py::test_a_device_row_for_control_fixes_keeps_what_its_vendor_row_gives`, `unit/test_quirks.py::test_a_device_row_replaces_its_vendor_row` and 5 more |
| uqe_RequestPause | `scenario/test_bind.py::test_a_teac_device_pauses_after_every_request_at_bind`, `unit/test_ep0.py::test_the_pause_follows_every_request_failed_or_not`, `unit/test_quirks.py::test_a_device_row_for_control_fixes_keeps_what_its_vendor_row_gives` and 1 more |
| uqe_InterfacePause | `unit/test_quirks.py::test_a_product_row_with_a_prefix_needs_the_prefix`, `unit/test_quirks.py::test_the_headsets_that_pause_after_set_interface_are_set_up_in_full_at_every_restart` |
| uqe_PartnerEndpoint | `unit/test_plan_quirks.py::test_a_fixed_partner_from_the_quirk_table_is_taken_first` |
| uqe_PartnerInterface | `unit/test_plan_quirks.py::test_a_fixed_partner_from_the_quirk_table_is_taken_first` |

## commands

| Item | Tests |
|---|---|
| UACCMD_DUMP | `golden/test_golden.py::test_the_dump_of_a_fixture_matches_its_golden_file`, `hw/test_smoke.py::test_the_dump_on_the_amiga_matches_the_host_s_golden_dump`, `unit/test_attr.py::test_a_long_name_is_cut_the_same_for_ahi_and_the_dump` and 1 more |
| UACCMD_OPEN | `hw/test_smoke.py::test_each_mode_plays_at_48_khz_on_its_alternate_paced_by_the_feedback`, `scenario/test_bind10.py::test_a_pair_opens_alternate_first_then_tells_both_endpoints_the_rate`, `scenario/test_controls.py::test_the_highest_rate_setting_caps_an_open_at_once` and 3 more |
| UACCMD_START | `hw/test_record.py::test_duplex_records_and_plays_on_one_clock`, `scenario/test_record.py::test_a_pair_that_only_plays_leaves_its_capture_endpoint_idle`, `scenario/test_record.py::test_a_recording_on_a_playing_pair_runs_the_capture_endpoint_until_it_stops` and 8 more |
| UACCMD_STOP | `hw/test_record.py::test_duplex_records_and_plays_on_one_clock`, `hw/test_smoke.py::test_each_mode_plays_at_48_khz_on_its_alternate_paced_by_the_feedback`, `hw/test_smoke.py::test_no_pair_is_open_once_the_program_freed_its_audio` and 19 more |
| UACCMD_CLOSE | `hw/test_smoke.py::test_no_pair_is_open_once_the_program_freed_its_audio` |
| UACCMD_CTRL_LIST | `scenario/test_controls.py::test_a_range_that_fails_is_not_asked_for_again_before_the_next_open`, `scenario/test_controls.py::test_a_trim_written_by_the_open_has_its_range_when_the_window_lists_it`, `scenario/test_controls.py::test_the_window_lists_every_row_and_a_shown_row_is_read_the_first_time` |
| UACCMD_CTRL_SET | `scenario/test_controls.py::test_the_window_is_refused_a_control_left_alone`, `scenario/test_controls.py::test_the_window_sets_a_user_row_and_is_refused_the_rows_others_own`, `scenario/test_equalizer.py::test_a_band_is_written_alone_clamped_and_only_when_it_changes` and 1 more |
| UACCMD_CTRL_WAIT | `scenario/test_controls.py::test_a_wait_is_kept_until_the_cache_moves`, `scenario/test_equalizer.py::test_a_band_that_changes_moves_the_row_so_a_waiting_window_sees_it` |
| UACCMD_STATUS | `scenario/test_status_page.py::test_a_function_without_a_control_polls_and_shows_nothing_to_read`, `scenario/test_status_page.py::test_a_snapshot_shows_the_jacks_signal_and_clocks_and_sends_no_request` |
| UACCMD_WATCH | `scenario/test_record.py::test_watching_the_status_page_leaves_the_capture_endpoint_idle`, `scenario/test_status_page.py::test_a_function_without_a_control_polls_and_shows_nothing_to_read`, `scenario/test_status_page.py::test_watching_reads_the_jack_and_signal_rows_and_each_poll_reads_them_again` and 1 more |
| UACCMD_CTRL_NAME | `unit/test_names.py::test_a_channel_is_named_by_its_position_else_by_its_number`, `unit/test_names.py::test_a_clock_selector_s_pins_are_its_clock_sources`, `unit/test_names.py::test_a_mixer_s_crosspoints_are_named_by_the_channels_they_join` and 9 more |
| UACCMD_CTRL_BANDS | `scenario/test_equalizer.py::test_a_band_is_written_alone_clamped_and_only_when_it_changes`, `scenario/test_equalizer.py::test_a_band_of_a_row_that_is_no_equalizer_is_refused`, `scenario/test_equalizer.py::test_a_band_that_changes_moves_the_row_so_a_waiting_window_sees_it` and 18 more |

## state transitions

| Item | Tests |
|---|---|
| UacBindingMachine: UACB_BINDING on UACBE_READY to UACB_READY | `unit/test_control_plane.py::test_every_state_and_event_pair_is_allowed_or_refused_as_designed` |
| UacBindingMachine: UACB_BINDING on UACBE_FAIL to UACB_GONE | `unit/test_control_plane.py::test_every_state_and_event_pair_is_allowed_or_refused_as_designed` |
| UacBindingMachine: UACB_READY on UACBE_RELEASE to UACB_DYING | `unit/test_control_plane.py::test_every_state_and_event_pair_is_allowed_or_refused_as_designed` |
| UacBindingMachine: UACB_DYING on UACBE_EXIT to UACB_GONE | `unit/test_control_plane.py::test_every_state_and_event_pair_is_allowed_or_refused_as_designed` |
| UacPairMachine: UACR_CLOSED on UACRE_OPEN to UACR_OPEN | `unit/test_control_plane.py::test_every_state_and_event_pair_is_allowed_or_refused_as_designed` |
| UacPairMachine: UACR_OPEN on UACRE_START to UACR_RUNNING | `unit/test_control_plane.py::test_every_state_and_event_pair_is_allowed_or_refused_as_designed` |
| UacPairMachine: UACR_OPEN on UACRE_CLOSE to UACR_CLOSED | `unit/test_control_plane.py::test_every_state_and_event_pair_is_allowed_or_refused_as_designed` |
| UacPairMachine: UACR_RUNNING on UACRE_STOP to UACR_OPEN | `unit/test_control_plane.py::test_every_state_and_event_pair_is_allowed_or_refused_as_designed` |
| UacPairMachine: UACR_RUNNING on UACRE_CLOSE to UACR_CLOSED | `unit/test_control_plane.py::test_every_state_and_event_pair_is_allowed_or_refused_as_designed` |
| UacPairMachine: UACR_RUNNING on UACRE_UNPLUG to UACR_TIMER | `unit/test_control_plane.py::test_every_state_and_event_pair_is_allowed_or_refused_as_designed` |
| UacPairMachine: UACR_RUNNING on UACRE_FAIL to UACR_TIMER | `unit/test_control_plane.py::test_every_state_and_event_pair_is_allowed_or_refused_as_designed` |
| UacPairMachine: UACR_TIMER on UACRE_STOP to UACR_OPEN | `unit/test_control_plane.py::test_every_state_and_event_pair_is_allowed_or_refused_as_designed` |
| UacPairMachine: UACR_TIMER on UACRE_CLOSE to UACR_CLOSED | `unit/test_control_plane.py::test_every_state_and_event_pair_is_allowed_or_refused_as_designed` |
| UacDomainMachine: UACKS_IDLE on UACKE_FIRST to UACKS_RUNNING | `unit/test_control_plane.py::test_every_state_and_event_pair_is_allowed_or_refused_as_designed` |
| UacDomainMachine: UACKS_RUNNING on UACKE_JOIN to UACKS_RUNNING | `unit/test_control_plane.py::test_every_state_and_event_pair_is_allowed_or_refused_as_designed` |
| UacDomainMachine: UACKS_RUNNING on UACKE_LEAVE to UACKS_RUNNING | `unit/test_control_plane.py::test_every_state_and_event_pair_is_allowed_or_refused_as_designed` |
| UacDomainMachine: UACKS_RUNNING on UACKE_LAST to UACKS_IDLE | `unit/test_control_plane.py::test_every_state_and_event_pair_is_allowed_or_refused_as_designed` |

## AHI attributes and controls

| Item | Tests |
|---|---|
| AHIDB_Author | `hw/test_smoke.py::test_the_modes_are_in_ahi_s_database` |
| AHIDB_Bits | `unit/test_attr.py::test_bits_are_16_for_16_bit_modes_and_the_devices_for_hifi` |
| AHIDB_Copyright | `hw/test_smoke.py::test_the_modes_are_in_ahi_s_database` |
| AHIDB_Frequencies | `unit/test_attr.py::test_frequencies_stop_at_the_rate_cap` |
| AHIDB_Frequency | `scenario/test_stream.py::test_a_rate_the_mode_lacks_opens_at_the_nearest_listed`, `unit/test_attr.py::test_frequencies_stop_at_the_rate_cap` |
| AHIDB_FullDuplex | `unit/test_attr.py::test_record_full_duplex_realtime_and_record_samples` |
| AHIDB_Index | `unit/test_attr.py::test_index_gives_the_nearest_rate` |
| AHIDB_Input | `hw/test_loopback.py::test_an_input_choice_records_its_input_on_both_sides`, `unit/test_attr.py::test_a_long_name_is_cut_the_same_for_ahi_and_the_dump`, `unit/test_attr.py::test_the_umc204hd_offers_its_channel_pairs` |
| AHIDB_Inputs | `hw/test_loopback.py::test_an_input_choice_records_its_input_on_both_sides`, `unit/test_attr.py::test_a_long_name_is_cut_the_same_for_ahi_and_the_dump`, `unit/test_attr.py::test_the_umc204hd_offers_its_channel_pairs` |
| AHIDB_MaxInputGain | `scenario/test_status_page.py::test_a_mode_gives_ahi_the_db_ranges_of_its_bound_levels` |
| AHIDB_MaxMonitorVolume | `hw/test_controls.py::test_the_modes_offer_the_device_s_volume_range`, `scenario/test_controls.py::test_a_level_s_db_range_is_its_range_unless_unusable`, `scenario/test_controls.py::test_a_unit_left_alone_is_neither_asked_nor_given_to_ahi` and 2 more |
| AHIDB_MaxOutputVolume | `scenario/test_status_page.py::test_a_mode_gives_ahi_the_db_ranges_of_its_bound_levels`, `scenario/test_status_page.py::test_over_each_output_s_own_volume_ahi_s_range_is_their_union` |
| AHIDB_MaxRecordSamples | `unit/test_attr.py::test_record_full_duplex_realtime_and_record_samples` |
| AHIDB_MinInputGain | `scenario/test_status_page.py::test_a_mode_gives_ahi_the_db_ranges_of_its_bound_levels` |
| AHIDB_MinMonitorVolume | `hw/test_controls.py::test_the_modes_offer_the_device_s_volume_range`, `scenario/test_controls.py::test_a_level_s_db_range_is_its_range_unless_unusable`, `scenario/test_controls.py::test_a_unit_left_alone_is_neither_asked_nor_given_to_ahi` and 2 more |
| AHIDB_MinOutputVolume | `scenario/test_status_page.py::test_a_mode_gives_ahi_the_db_ranges_of_its_bound_levels`, `scenario/test_status_page.py::test_over_each_output_s_own_volume_ahi_s_range_is_their_union` |
| AHIDB_Output | `unit/test_attr.py::test_a_long_name_is_cut_the_same_for_ahi_and_the_dump`, `unit/test_attr.py::test_the_umc204hd_offers_its_channel_pairs` |
| AHIDB_Outputs | `unit/test_attr.py::test_a_long_name_is_cut_the_same_for_ahi_and_the_dump`, `unit/test_attr.py::test_the_umc204hd_offers_its_channel_pairs` |
| AHIDB_Realtime | `unit/test_attr.py::test_record_full_duplex_realtime_and_record_samples` |
| AHIDB_Record | `unit/test_attr.py::test_record_full_duplex_realtime_and_record_samples` |
| AHIDB_Version | `hw/test_smoke.py::test_the_modes_are_in_ahi_s_database` |
| AHIC_Input | `scenario/test_controls.py::test_choosing_a_pin_input_sets_the_selector_and_one_out_of_range_is_passed_over`, `unit/test_portmap.py::test_a_selector_on_the_record_path_gives_its_pins_as_inputs`, `unit/test_portmap.py::test_a_selector_the_host_cannot_set_offers_channel_choices_instead` |
| AHIC_InputGain | `scenario/test_controls.py::test_ahi_s_input_gain_goes_to_the_record_path_s_volume` |
| AHIC_MonitorVolume | `unit/test_portmap.py::test_a_volume_from_an_input_to_an_output_is_the_monitor` |
| AHIC_Output | `scenario/test_controls.py::test_a_branch_mute_on_each_channel_is_set_on_each`, `scenario/test_controls.py::test_choosing_an_output_switches_the_branch_mutes`, `unit/test_portmap.py::test_outputs_with_their_own_mutes_are_switched_by_them` |
| AHIC_OutputVolume | `hw/test_controls.py::test_ahi_s_output_volume_goes_on_the_master_and_level_0_mutes`, `hw/test_loopback.py::test_output_volume_steps_land_on_their_levels`, `scenario/test_controls.py::test_ahi_s_output_volume_goes_on_the_master_and_level_0_mutes` and 4 more |

# usbaudio2.class - USB Audio Class functions as AHI modes. Binds the AudioControl interface of an ADC 2.0 function
# (protocol 0x20), and of an ADC 1.0 one (0x00) that usbaudio.class, asked first, does not take or that the user
# binds to this class. The sources sit in one folder per subsystem, lowest first, and their includes are written
# from this folder ("model/uac_model.h"); the glue is usbaudio2.class.c and glue/.
# The generic blocks it builds on are the class framework's (neptune_class/common/, design §2). tests/ is the
# test suite (tests/run.sh): only its rig, tests/rig, is built here. PRI -120, as usbaudio.class: never in ROM.
add_neptune_class(usbaudio2 BASETYPE NepAudio2Base PRI -120 GUI
    INCLUDE usbaudio2.h
    BLOCKS desc steps strbuf ep0 ep0_psd task status_psd iso timer
    SOURCES
        model/uac_set.c model/uac_model.c model/uac_kinds.c model/uac_graph.c model/uac_names.c
        ports/uac_amiga.c
        quirks/uac_quirks.c
        settings/uac_settings.c
        front/uac_parse.c front/uac_parse_build.c front/uac_parse_control.c front/uac_parse_stream.c
        front/uac_parse10.c front/uac_parse10_entity.c front/uac_parse10_control.c front/uac_parse10_stream.c
        front/uac_parse10_rates.c
        front/uac_parse20.c front/uac_parse20_entity.c front/uac_parse20_control.c front/uac_parse20_stream.c
        front/uac_source.c
        codec/uac_request.c codec/uac_codec20.c codec/uac_codec10.c
        engine/uac_pacer.c engine/uac_convert.c engine/uac_engine.c engine/uac_capture.c
        clock/uac_rates.c clock/uac_clock.c clock/uac_clock_endpoint.c
        control/uac_control.c control/uac_bands.c control/uac_db.c control/uac_status.c
        stream/uac_plan.c stream/uac_stream.c stream/uac_stream_plan.c stream/uac_stream_open.c
        stream/uac_stream_run.c stream/uac_stream_supervisor.c
        portmap/uac_portmap.c portmap/uac_portmap_graph.c portmap/uac_portmap_choices.c
        portmap/uac_portmap_modes.c portmap/uac_portmap_names.c portmap/uac_attr.c
        diag/uac_diag.c diag/uac_snapshot.c diag/uac_summary.c
        binding/uac_apply.c binding/uac_bind.c binding/uac_binding.c binding/uac_controls.c binding/uac_open.c
        binding/uac_units.c binding/uac_watch.c
        ahi/uac_ahi.c
        glue/uac_unit.c glue/uac_store.c
        gui/usbaudio2.gui.c gui/uac_gui_cache.c gui/uac_gui_device.c gui/uac_gui_playback.c
        gui/uac_gui_controls.c gui/uac_gui_eq.c gui/uac_gui_status.c gui/uac_gui_fixes.c)

# Every CPU the release builds for (68020 and up) reads a word or long at any address, so gcc may too:
# a little-endian field read byte by byte then compiles to one load and a swap. Under LTO the code is
# generated at the link, so the link gets the flag as well.
target_compile_options(usbaudio2_class PRIVATE -mno-strict-align)
target_link_options(usbaudio2_class PRIVATE -mno-strict-align)

# The hardware suite's rig, USBAudio2Test (test-strategy §9)
add_subdirectory(tests/rig)

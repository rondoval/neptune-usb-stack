# USBAudio2Test, the hardware suite's rig (test-strategy §9): an Amiga CLI the hardware tiers run through
# amimcp. It calls the class's private methods and reads the class's own header for them. Built with the
# class, so a change that breaks it fails the build; not shipped (cmake/Packaging.cmake installs only the
# targets it names).
add_executable(USBAudio2Test USBAudio2Test.c rig_class.c rig_play.c rig_record.c rig_signal.c rig_device.c)
add_dependencies(USBAudio2Test neptune_sfd_headers neptune_class_sfd_headers)
target_compile_options(USBAudio2Test PRIVATE
    -Os                            # a cold shell command: size over speed
    -DNEPTUNE_BASE_NAME=ps)
target_include_directories(USBAudio2Test PRIVATE
    ${PROJECT_SOURCE_DIR}/include
    ${PROJECT_SOURCE_DIR}/neptune_class    # the class framework: the blocks usbaudio2.h includes
    ${CMAKE_CURRENT_SOURCE_DIR}/../..)   # the class's folder: usbaudio2.h and its includes
target_link_libraries(USBAudio2Test PRIVATE neptune_headers neptune_class_headers)
nep_debug_finalize(USBAudio2Test)

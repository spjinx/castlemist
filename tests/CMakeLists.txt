# =============================================================================
# castlemist unit tests
#
# One executable per layer, so a failure names the layer immediately and a test
# binary only links what it is actually testing -- a `core` failure can never be
# caused by a Direct3D device that would not create.
#
#   ctest --preset debug
#   build/debug/bin/cm_test_native.exe method0   # run one group directly
#
# Tests that need a real Gw2.dat, a sound device or a GPU skip themselves rather
# than fail; see docs/testing.md.
# =============================================================================

add_library(castlemist_test_framework STATIC framework/test_main.cpp)
target_include_directories(castlemist_test_framework
    PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/framework"
    PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../include")

# -----------------------------------------------------------------------------
# castlemist_add_checked_test(<name> EXIT <code> COMMAND <program> [args...])
#
# A CTest entry whose exit code is checked as well as its output: the program runs
# under tests/expect_exit.cmake, which passes its output on only when it exits with
# <code>. PASS_REGULAR_EXPRESSION alone ignores the exit code, so every entry that
# sets one is registered through here (checked at the end of this file). <program>
# is a path or a generator expression, not a bare target name.
# -----------------------------------------------------------------------------
function(castlemist_add_checked_test name)
    cmake_parse_arguments(ARG "" "EXIT" "COMMAND" ${ARGN})
    if (NOT DEFINED ARG_EXIT OR NOT ARG_COMMAND)
        message(FATAL_ERROR "castlemist_add_checked_test(${name}): EXIT and COMMAND are required")
    endif()
    add_test(NAME ${name}
             COMMAND "${CMAKE_COMMAND}" "-DEXPECT_EXIT=${ARG_EXIT}" "-DLOG=${CMAKE_BINARY_DIR}/expect_exit/${name}.log"
                     -P "${PROJECT_SOURCE_DIR}/tests/expect_exit.cmake" -- ${ARG_COMMAND})
    set_property(GLOBAL APPEND PROPERTY CASTLEMIST_CHECKED_TESTS ${name})
endfunction()

# -----------------------------------------------------------------------------
# castlemist_add_harness_ctest(<ctest name> <target> [TIMEOUT <s>] [ARGS <args...>]
#                              [REPEATS <group.name...>])
#
# One CTest entry that runs a cm_test_* executable. CM_TEST_NAME keys its gate
# report (tests/framework/test_main.cpp), and gate_config.json lists it, so the
# gate runner can tell a run that wrote no report (a crash, a timeout) from one
# that passed, and check that the entries of one executable run each of its cases
# exactly once. REPEATS names the cases this entry deliberately runs a second time
# (a case another entry also runs); any other case run twice fails the gate.
# -----------------------------------------------------------------------------
function(castlemist_add_harness_ctest name target)
    cmake_parse_arguments(ARG "" "TIMEOUT" "ARGS;REPEATS" ${ARGN})
    if (NOT ARG_TIMEOUT)
        set(ARG_TIMEOUT 120)
    endif()
    add_test(NAME ${name} COMMAND ${target} ${ARG_ARGS})
    set_tests_properties(${name} PROPERTIES TIMEOUT ${ARG_TIMEOUT} ENVIRONMENT "CM_TEST_NAME=${name}")
    castlemist_gate_harness(${name} ${target} ARGS ${ARG_ARGS} REPEATS ${ARG_REPEATS})
endfunction()

# -----------------------------------------------------------------------------
# castlemist_add_test(<layer> SOURCES <files...> DEPS <targets...>
#                             [PRIVATE_HEADERS <dirs...>] [NO_CTEST]
#                             [GATE_EXEMPT <reason>])
#
# PRIVATE_HEADERS grants access to a layer's internal headers (internal.h,
# detail/state.h, detail/app_state.h) for the tests that exercise the seams
# between a layer's own files. NO_CTEST builds the executable without the
# default one-entry registration, for a layer split over several entries.
#
# Every executable built here is declared to the gate (gate_config.json "targets")
# whether or not it registers an entry, so one that has no harness entry at all
# fails the gate's coverage check instead of dropping out of it. GATE_EXEMPT is
# for an executable whose cases are not product tests (the gate's own self-test,
# whose cases skip and fail on purpose); the reason is recorded in the report.
# -----------------------------------------------------------------------------
function(castlemist_add_test layer)
    cmake_parse_arguments(ARG "NO_CTEST" "GATE_EXEMPT" "SOURCES;DEPS;PRIVATE_HEADERS" ${ARGN})
    set(_target cm_test_${layer})

    add_executable(${_target} ${ARG_SOURCES})
    target_link_libraries(${_target} PRIVATE castlemist_test_framework ${ARG_DEPS})
    castlemist_link_runtime(${_target})
    if (ARG_PRIVATE_HEADERS)
        target_include_directories(${_target} PRIVATE ${ARG_PRIVATE_HEADERS})
    endif()
    set_target_properties(${_target} PROPERTIES FOLDER "castlemist/tests")
    castlemist_gate_target(${_target} "${ARG_GATE_EXEMPT}")

    if (NOT ARG_NO_CTEST)
        castlemist_add_harness_ctest(${layer} ${_target})
    endif()
endfunction()

# -----------------------------------------------------------------------------
# castlemist_split_ctest(<layer> <part> <groups> [<part> <groups>]...)
#
# A large test program as several CTest entries, which run at the same time:
# <layer>_<part> runs the test groups of the list <groups>, and <layer> all others,
# so a new group is always run. For an executable made with NO_CTEST. The gate checks
# that each case runs once. The times that shaped the lists are in docs/testing.md.
# -----------------------------------------------------------------------------
function(castlemist_split_ctest layer)
    set(_rest "")
    set(_parts ${ARGN})
    while (_parts)
        list(POP_FRONT _parts _part _groups)
        string(REPLACE "," ";" _groups "${_groups}")
        set(_mine "")
        foreach(_g IN LISTS _groups)
            list(APPEND _mine --group=${_g})
            list(APPEND _rest --exclude-group=${_g})
        endforeach()
        castlemist_add_harness_ctest(${layer}_${_part} cm_test_${layer} ARGS --require-match ${_mine})
    endwhile()
    castlemist_add_harness_ctest(${layer} cm_test_${layer} ARGS ${_rest})
endfunction()

# The harness's gate rules (tests/test_gate_selftest.cpp). Each entry fixes its own gate and
# clears the real-data and gate variables, so it means the same in a hand run and in either
# gate. Each checks the exit code (castlemist_add_checked_test) and the harness's own message,
# so neither a crash nor a wrong exit code can pass for the expected outcome.
castlemist_add_test(gate_selftest NO_CTEST SOURCES test_gate_selftest.cpp
    GATE_EXEMPT "the gate's own self-test: its cases skip and fail on purpose; run by gate_selftest_*")
set(_cm_gate_clear "CM_TEST_REPORT_DIR=" "CM_TEST_ALLOW_SKIPS=" "CM_TEST_NAME=" "CM_TEST_RUN_ID=")
# The real-data variables come from the harness's own list (kDataVars in framework/test_main.cpp),
# so one added there is cleared here too. A missed one made the data-free self-tests fail under
# the Real Data gate, which sets it (review R26 H1).
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/framework/test_main.cpp" _cm_main_src)
string(REGEX MATCH "kDataVars\\[\\] = {[^}]*}" _cm_data_vars "${_cm_main_src}")
string(REGEX MATCHALL "\"[A-Z0-9_]+\"" _cm_data_vars "${_cm_data_vars}")
if (NOT _cm_data_vars)
    message(FATAL_ERROR "could not read kDataVars from tests/framework/test_main.cpp")
endif()
foreach(_v IN LISTS _cm_data_vars)
    string(REPLACE "\"" "" _v "${_v}")
    list(APPEND _cm_gate_clear "${_v}=")
endforeach()
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS framework/test_main.cpp)
function(_cm_gate_selftest name gate exit regex)
    castlemist_add_checked_test(gate_selftest_${name} EXIT ${exit}
        COMMAND "$<TARGET_FILE:cm_test_gate_selftest>" ${ARGN})
    set_tests_properties(gate_selftest_${name} PROPERTIES TIMEOUT 30
        ENVIRONMENT "${_cm_gate_clear};CM_TEST_GATE=${gate}" PASS_REGULAR_EXPRESSION "${regex}")
endfunction()
# Hand runs keep their behaviour: skips pass, a filter that matches nothing passes.
_cm_gate_selftest(hand_run_skips_pass "" 0 "1 passed, 0 failed, 4 skipped")
_cm_gate_selftest(hand_run_zero_match_passes "" 0 "0 passed, 0 failed, 0 skipped" no_such_case)
_cm_gate_selftest(datafree_accepts_data "datafree" 0 "1 passed, 0 failed, 2 skipped"
    --group=pass --group=data --group=optin)
_cm_gate_selftest(realdata_accepts_optin "realdata" 0 "1 passed, 0 failed, 1 skipped" --group=pass --group=optin)
# The red paths.
_cm_gate_selftest(datafree_rejects_plain "datafree" 1
    "UNEXPECTED: a plain skip fails the datafree gate.*FAIL: 1 unexpected skip" --group=plain)
_cm_gate_selftest(realdata_rejects_data "realdata" 1
    "UNEXPECTED: a data skip fails the realdata gate.*FAIL: 1 unexpected skip" --group=data)
_cm_gate_selftest(datafree_rejects_device "datafree" 1
    "UNEXPECTED: a device skip fails the datafree gate" --group=device)
_cm_gate_selftest(datafree_rejects_zero_match "datafree" 1
    "FAIL: the selection .* matches no case of 5" no_such_case)
_cm_gate_selftest(hand_run_require_match "" 1
    "FAIL: the selection .* matches no case of 5" --require-match --group=no_such_group)
# Each selector on its own: one live and one dead filter still fails, and so does an
# exclusion that names nothing.
_cm_gate_selftest(datafree_rejects_dead_selector "datafree" 1
    "FAIL: the filter \"no_such_case\" matches no case that is not excluded" pass.passes no_such_case)
_cm_gate_selftest(datafree_rejects_dead_exclusion "datafree" 1
    "FAIL: --exclude-group=no_such_group names no registered group" --group=pass --exclude-group=no_such_group)
_cm_gate_selftest(hand_run_rejects_empty_selector "" 2 "empty value for --group=" --group=)
_cm_gate_selftest(hand_run_rejects_unknown_option "" 2 "unknown option --no-such-option" --no-such-option)
_cm_gate_selftest(datafree_rejects_data_env "datafree" 3
    "gate error: GW2_TEST_DAT is set in the data-free gate" --group=pass)
set_tests_properties(gate_selftest_datafree_rejects_data_env PROPERTIES
    ENVIRONMENT "${_cm_gate_clear};CM_TEST_GATE=datafree;GW2_TEST_DAT=C:/nowhere/Gw2.dat")
_cm_gate_selftest(datafree_rejects_arcdps_env "datafree" 3
    "gate error: GW2_TEST_ARCDPS_LOG is set in the data-free gate" --group=pass)
set_tests_properties(gate_selftest_datafree_rejects_arcdps_env PROPERTIES
    ENVIRONMENT "${_cm_gate_clear};CM_TEST_GATE=datafree;GW2_TEST_ARCDPS_LOG=C:/nowhere/log.zevtc")
_cm_gate_selftest(datafree_setup_failure_is_an_error "datafree" 3
    "gate error: process setup fails_when_asked failed" --group=pass)
set_tests_properties(gate_selftest_datafree_setup_failure_is_an_error PROPERTIES
    ENVIRONMENT "${_cm_gate_clear};CM_TEST_GATE=datafree;CM_SELFTEST_FAIL_SETUP=1")
# A report that cannot be written (its folder is a file) exits 4, whatever the cases did.
file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/gate_selftest")
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/gate_selftest/not_a_dir" "")
_cm_gate_selftest(datafree_report_write_failure "datafree" 4
    "FAIL: the gate report .* could not be written" --group=pass)
set_tests_properties(gate_selftest_datafree_report_write_failure PROPERTIES
    ENVIRONMENT "${_cm_gate_clear};CM_TEST_GATE=datafree;CM_TEST_NAME=selftest;CM_TEST_REPORT_DIR=${CMAKE_CURRENT_BINARY_DIR}/gate_selftest/not_a_dir")
# A report whose rename can never succeed (a folder holds its name) exits 4 too: the
# transient-lock retry (replace_file_retrying) gives up at once for it, saying why.
file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/gate_selftest/blocked/blocked.json")
_cm_gate_selftest(datafree_report_rename_failure "datafree" 4
    "FAIL: the gate report .*blocked.json could not be written \\(renaming .*blocked.json.tmp failed: .*a folder or read-only"
    --group=pass)
set_tests_properties(gate_selftest_datafree_report_rename_failure PROPERTIES
    ENVIRONMENT "${_cm_gate_clear};CM_TEST_GATE=datafree;CM_TEST_NAME=blocked;CM_TEST_REPORT_DIR=${CMAKE_CURRENT_BINARY_DIR}/gate_selftest/blocked")
# The gate runner clears every opt-in switch a test reads (review W1 L3): sources only.
castlemist_add_checked_test(gate_opt_in_vars_cleared EXIT 0
    COMMAND "${CMAKE_COMMAND}" "-DSRC=${PROJECT_SOURCE_DIR}" -P "${CMAKE_CURRENT_SOURCE_DIR}/gate_opt_in_vars.cmake")
set_tests_properties(gate_opt_in_vars_cleared PROPERTIES TIMEOUT 60
    PASS_REGULAR_EXPRESSION "OPT-IN OK" FAIL_REGULAR_EXPRESSION "OPT-IN FAIL")

castlemist_add_test(native
    SOURCES test_native_method0.cpp test_native_entry_read.cpp test_native_shared_tables.cpp test_native_atex.cpp test_native_amat.cpp test_native_pose.cpp
            test_native_dat_lookup.cpp test_native_materials.cpp test_native_morphs.cpp test_native_dxbc_ir.cpp
            test_native_granny_anim.cpp test_native_granny_animhash.cpp test_native_token64.cpp
            test_native_audio_bank.cpp test_native_binary_parser.cpp reference_binary_parser.cpp
    DEPS    castlemist::native)
# test_native_dxbc_ir reads the shader fixtures under tests/data/amat (no Gw2.dat).
target_compile_definitions(cm_test_native PRIVATE
    CM_TEST_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/data")

castlemist_add_test(core
    SOURCES test_core_bytes.cpp
            test_core_packfile.cpp
            test_core_text.cpp
            test_problem_report.cpp
            test_core_env.cpp
            test_core_job_progress.cpp
            test_cli_reference.cpp
    DEPS    castlemist::core)
# test_cli_reference reads the programs' sources (tools/gw2dat_cli/main.cpp...) to keep the
# command-line reference (castlemist/core/cli_reference.h) the same as what they parse.
target_compile_definitions(cm_test_core PRIVATE CM_SOURCE_DIR="${PROJECT_SOURCE_DIR}")

castlemist_add_test(format
    SOURCES test_format_dds.cpp
            test_format_chat_link.cpp
            test_format_map_markers.cpp test_format_map_pictures.cpp test_format_world_map.cpp
            test_format_map_routes.cpp test_format_vista_flights.cpp
            test_format_chat_link_list.cpp
            test_format_collectibles.cpp test_format_more_skins.cpp test_format_decorations.cpp test_format_achievements.cpp test_format_books.cpp test_format_book_text.cpp test_format_talks.cpp
            test_format_gem_store.cpp
            test_format_museum.cpp
            test_format_build_book.cpp
            test_format_transformations.cpp
            test_format_recipes.cpp
            test_format_stories.cpp
            test_format_chat_link_words.cpp
            test_format_strs.cpp
            test_format_strs_keys.cpp
            test_format_content_schema.cpp
            test_format_content_names.cpp
            test_format_content_text_names.cpp
            test_format_content_professions.cpp
            test_format_content_objects.cpp
            test_format_content_fields.cpp
            test_format_tooltip.cpp
            test_format_face_sliders.cpp
            test_format_saved_look.cpp
            test_format_infusions.cpp
            test_format_content_object_store.cpp
            test_format_collision_manifest.cpp
            test_format_model_collision.cpp
            test_format_composite.cpp
            test_format_struct_template.cpp
            test_format_template_generator.cpp
            test_format_star_field.cpp
            test_format_portal_manifest.cpp test_format_asset_manifest.cpp
            test_format_map_metadata.cpp
            test_format_map_shadow.cpp
            test_format_web.cpp
            test_format_font_files.cpp test_format_picture_compare.cpp test_format_colour_match.cpp
    DEPS    castlemist::format)
castlemist_brotli_runtime(cm_test_format)

castlemist_add_test(character
    SOURCES test_character_key_store.cpp
            test_character_key_vault.cpp
            test_character_key_source.cpp
            test_character_http.cpp
            test_character_api.cpp
            test_character_resolver.cpp
            test_character_manifest_json.cpp
            test_character_look_store.cpp
            test_character_dress_store.cpp
            test_character_closet_store.cpp
            test_character_favorites_store.cpp
    DEPS    castlemist::character ext::json crypt32 ws2_32)
target_compile_definitions(cm_test_character PRIVATE
    CM_TEST_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/data"
    CM_TEST_SCRATCH_DIR="${CMAKE_CURRENT_BINARY_DIR}/fs_sandbox")   # key_vault: synthetic keys under the build tree

castlemist_add_test(db
    SOURCES test_db_index.cpp test_db_type_names.cpp test_db_data_status.cpp test_db_index_builder.cpp test_db_sniff.cpp
            test_db_asset_age.cpp test_db_whats_new.cpp test_db_map_note_store.cpp test_db_catalog_facts.cpp test_db_entry_kind.cpp
            test_db_fact_filter.cpp
    DEPS    castlemist::db ext::sqlite)
# The abrupt-exit tests start this and kill it (review R20 #14).
add_executable(cm_index_child index_child_main.cpp)
target_link_libraries(cm_index_child PRIVATE castlemist::db ext::sqlite)
castlemist_link_runtime(cm_index_child)
set_target_properties(cm_index_child PROPERTIES FOLDER "castlemist/tests")
add_dependencies(cm_test_db cm_index_child)
target_compile_definitions(cm_test_db PRIVATE CM_INDEX_CHILD_EXE="$<TARGET_FILE:cm_index_child>")
# ~70 s alone (the index_db open/close stress test and fsync-backed generation tests);
# give it room when other builds share the machine.
set_tests_properties(db PROPERTIES TIMEOUT 600)

# Add-ons. cm_fake_addon is the program of somebody else: it answers, crashes, hangs, writes too much...
castlemist_add_test(addon
    SOURCES test_addon_manifest.cpp test_addon_folders.cpp test_addon_answer.cpp test_addon_run.cpp test_ui_shell_addons.cpp
    DEPS    castlemist::addon castlemist::ui ext::json)
add_executable(cm_fake_addon fake_addon.cpp)
castlemist_link_runtime(cm_fake_addon)
set_target_properties(cm_fake_addon PROPERTIES FOLDER "castlemist/tests")
add_dependencies(cm_test_addon cm_fake_addon)
target_compile_definitions(cm_test_addon PRIVATE CM_FAKE_ADDON="$<TARGET_FILE:cm_fake_addon>" CM_SOURCE_DIR="${PROJECT_SOURCE_DIR}")

castlemist_add_test(media
    SOURCES test_media_audio.cpp test_media_bink.cpp test_media_loop_mixer.cpp test_media_reverb.cpp test_media_music.cpp
    DEPS    castlemist::media
    PRIVATE_HEADERS "${PROJECT_SOURCE_DIR}/src/media")
# test_media_audio reads the synthetic Ogg Vorbis clip under tests/data/audio.
target_compile_definitions(cm_test_media PRIVATE
    CM_TEST_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/data")

castlemist_add_test(extract
    SOURCES test_extract_clip_visibility.cpp test_extract_classify.cpp test_extract_damaged.cpp
            test_extract_summary.cpp
            test_extract_textpack_listing.cpp
            test_extract_material_slots.cpp
            test_extract_material_edit.cpp
            test_extract_clip_material_anim.cpp test_extract_clip_shapes.cpp
            test_extract_model_load.cpp test_extract_gadget_states.cpp test_extract_item_versions.cpp test_extract_model_looks.cpp test_extract_capture_ring.cpp test_format_gadgets.cpp
            test_extract_cloth_mesh.cpp
            test_extract_lod_view.cpp
            test_extract_collision_preview.cpp
            test_extract_skeleton_nodes.cpp
            test_extract_name_guess.cpp
            test_extract_name_guess_reader.cpp
            test_extract_audio_bank.cpp
            test_extract_anim_view.cpp test_extract_aim.cpp test_extract_billboard.cpp test_extract_portrait.cpp test_extract_skill_play.cpp test_extract_pose_edit.cpp
            test_extract_feet.cpp test_extract_ground_pass.cpp
            test_extract_springs.cpp test_extract_worn_live.cpp test_extract_trail.cpp test_extract_ride_trail.cpp
            test_extract_audio_view.cpp
            test_extract_sound_fields.cpp test_extract_footsteps.cpp test_extract_sound_code.cpp test_extract_character_sound.cpp test_extract_creature_steps.cpp test_extract_echo_settings.cpp test_extract_sound_mixes.cpp
            test_extract_anim_docs.cpp
            test_extract_cinematic_view.cpp test_extract_cinematic_music.cpp test_extract_cinematic_play.cpp
            test_extract_old_file.cpp test_extract_load_lists.cpp test_extract_music.cpp test_extract_unused_files.cpp
            test_extract_movie_subtitles.cpp
            test_extract_map_shadow.cpp
            test_extract_material_view.cpp test_extract_pimg_paged.cpp test_extract_preview_shape.cpp
            test_extract_entry_identity.cpp test_extract_model_similar.cpp test_extract_dxbc_run.cpp
            test_extract_exe_shaders.cpp test_extract_seat_pose.cpp
            test_extract_compare_bytes.cpp test_extract_compare_struct.cpp test_extract_compare_files.cpp
            test_extract_model_facts.cpp test_extract_picture_search.cpp
    DEPS    castlemist::extract ext::stb
    PRIVATE_HEADERS "${PROJECT_SOURCE_DIR}/src/extract")

# End-to-end extraction against a real Gw2.dat. Skips itself when the archive is
# absent, so it is safe to leave enabled; GW2_TEST_DAT overrides the location.
#
# One executable, four CTest entries by group, so the Real Data gate can run them
# side by side and each gets a limit sized to it. The single 600 s entry overran on
# 2026-12-05; measured that day on a loaded machine: dat_extract 332 s,
# dat_world_export 347 s, dat_bink 4 s. dat_index_clues (the
# index's name-guess clues; it builds a content map) took 238 s alone on 2026-12-06.
# dat_extract takes every group the others do not name, so a new group is never left
# unregistered.
castlemist_add_test(dat NO_CTEST
    SOURCES test_extract_dat.cpp test_exportgltf_world_dat.cpp test_media_bink_dat.cpp
            test_extract_name_guess_dat.cpp test_collision_manifest_dat.cpp test_small_formats_dat.cpp
            test_catalog_facts_dat.cpp test_extract_audio_view_dat.cpp test_ui_anim_rig_dat.cpp
            test_extract_anim_docs_dat.cpp test_format_portal_manifest_dat.cpp
            test_tables_dat.cpp test_map_sounds_dat.cpp test_map_names_dat.cpp test_map_markers_dat.cpp test_sprite_law_dat.cpp test_map_routes_dat.cpp test_vista_flights_dat.cpp test_world_map_sound_set_dat.cpp test_world_echo_dat.cpp test_cinematic_music_dat.cpp
            test_format_map_shadow_dat.cpp test_world_sky_live_dat.cpp test_map_shadow_use_dat.cpp test_struct_tree_dat.cpp reference_binary_parser.cpp
            test_extract_cinematic_view_dat.cpp test_extract_cinematic_play_dat.cpp test_movie_subtitles_dat.cpp test_web_formats_dat.cpp test_material_view_dat.cpp test_exe_shaders_dat.cpp
            test_billboard_dat.cpp test_pimg_paged_dat.cpp test_entry_identity_dat.cpp test_model_collision_dat.cpp test_portrait_dat.cpp
            test_content_objects_dat.cpp test_content_fields_dat.cpp test_chat_link_list_dat.cpp test_collectibles_dat.cpp test_more_skins_dat.cpp test_achievements_dat.cpp test_content_text_names_dat.cpp test_model_similar_dat.cpp test_extract_music_dat.cpp test_file_links_dat.cpp test_far_copies_dat.cpp test_gadget_states_dat.cpp test_books_dat.cpp test_talks_dat.cpp test_tooltip_dat.cpp
            test_gem_store_dat.cpp test_compare_dat.cpp
            test_museum_dat.cpp test_shared_tables_dat.cpp
            test_build_book_dat.cpp
            test_model_looks_dat.cpp
            test_model_facts_dat.cpp
            test_skill_book_dat.cpp test_skill_bars_dat.cpp test_emote_book_dat.cpp test_skill_sounds_dat.cpp test_emote_sounds_dat.cpp
            test_creature_fight_dat.cpp
            test_transformations_dat.cpp
            test_map_pictures_dat.cpp
            test_clip_follow_dat.cpp
            test_feet_dat.cpp test_ground_pass_dat.cpp
            test_recipes_dat.cpp
            test_springs_dat.cpp
            test_stories_dat.cpp test_picture_search_dat.cpp
    DEPS    castlemist::extract castlemist::exportgltf castlemist::world castlemist::fxsim castlemist::ui ext::json
            ext::stb)
castlemist_brotli_runtime(cm_test_dat)
castlemist_add_harness_ctest(dat_extract cm_test_dat TIMEOUT 1200
    ARGS --exclude-group=world_export_dat --exclude-group=bink_dat --exclude-group=index_clues_dat
         --exclude-group=movie_subtitles_dat)
castlemist_add_harness_ctest(dat_world_export cm_test_dat TIMEOUT 1500
    ARGS --require-match --group=world_export_dat)
castlemist_add_harness_ctest(dat_bink cm_test_dat TIMEOUT 300
    ARGS --require-match --group=bink_dat)
# Loads a textbase and no keys, which the other groups must not see.
castlemist_add_harness_ctest(dat_movie_subtitles cm_test_dat TIMEOUT 300
    ARGS --require-match --group=movie_subtitles_dat)
castlemist_add_harness_ctest(dat_index_clues cm_test_dat TIMEOUT 900
    ARGS --require-match --group=index_clues_dat)
# world_export_dat.spirit_vale runs tools/world/validate_manifest.py from the source tree.
target_compile_definitions(cm_test_dat PRIVATE CM_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
# mapstars.star_field_cli_187544 runs gw2dat_cli star-field against the real file.
if (CASTLEMIST_BUILD_TOOLS)
    target_compile_definitions(cm_test_dat PRIVATE CM_GW2DAT_CLI="$<TARGET_FILE:gw2dat_cli>")
    add_dependencies(cm_test_dat gw2dat_cli)
endif()
# long_path.h's remove_tree: the Spirit Vale export now holds paths past MAX_PATH;
# bink_search.h: the data-free gate's guard on the Bink runtime search; src/ for
# "extract/internal.h", the PIMG and AMSP readers test_small_formats_dat.cpp runs
# (named by its folder: exportgltf has an internal.h too).
target_include_directories(cm_test_dat PRIVATE "${PROJECT_SOURCE_DIR}/src/exportgltf" "${PROJECT_SOURCE_DIR}/src/media"
                                               "${PROJECT_SOURCE_DIR}/src")

castlemist_add_test(world
    SOURCES test_world.cpp test_world_map_paint.cpp test_world_water_shape.cpp test_world_walk.cpp test_world_mover.cpp test_world_travel.cpp test_world_updrafts.cpp test_world_follow_camera.cpp test_world_path_follower.cpp test_world_stream.cpp test_world_materials.cpp test_world_cells.cpp test_world_bake.cpp
            test_world_zones.cpp test_world_homestead.cpp test_world_chunks.cpp
            test_world_decals.cpp test_world_zone_tint.cpp test_world_map_sound_set.cpp test_world_sound_areas.cpp test_world_echo_scan.cpp test_world_sound_choice.cpp test_world_sound_walls.cpp test_world_dat_read.cpp test_world_map_states.cpp test_world_ground_kinds.cpp test_world_live_place.cpp test_world_live_moments.cpp test_map_wind.cpp test_world_prop_places.cpp test_world_map_changes.cpp test_world_map_note.cpp test_world_map_piece.cpp
    DEPS    castlemist::world)

# World-layer tests against a real Gw2.dat; skip when it is absent.
#
# Three CTest entries by case name. The single 900 s entry overran on 2026-12-05 (910 s);
# measured the same day on a loaded machine, all 36 cases took 1578 s: zones_* and
# zon2_* 458 s, materials_* and water_* 538 s, the rest 582 s.
# world_dat takes every case the other two do not name.
castlemist_add_test(world_dat NO_CTEST
    SOURCES test_world_dat.cpp test_world_map_dat.cpp test_water_shape_dat.cpp test_map_states_dat.cpp test_day_clock_dat.cpp test_decorations_dat.cpp test_world_prop_places_dat.cpp test_world_map_piece_dat.cpp
    DEPS    castlemist::db castlemist::world castlemist::extract castlemist::exportgltf castlemist::ripper)
castlemist_add_harness_ctest(world_dat_zones cm_test_world_dat TIMEOUT 1500
    ARGS --require-match world_dat.zones_ world_dat.zon2_)
castlemist_add_harness_ctest(world_dat_materials_water cm_test_world_dat TIMEOUT 1500
    ARGS --require-match world_dat.materials_ world_dat.water_)
castlemist_add_harness_ctest(world_dat cm_test_world_dat TIMEOUT 1500
    ARGS --exclude=world_dat.zones_ --exclude=world_dat.zon2_ --exclude=world_dat.materials_ --exclude=world_dat.water_)

castlemist_add_test(sim
    SOURCES test_sim_cloth.cpp
    DEPS    castlemist::sim)

castlemist_add_test(npc
    SOURCES test_npc.cpp test_creature_book.cpp
    DEPS    castlemist::npc
    PRIVATE_HEADERS "${PROJECT_SOURCE_DIR}/src/npc")

# Armor sets: the grouping on synthetic facts, and (with GW2_TEST_DAT + GW2_TEST_INDEX_DB) the
# live game's sets and a set dressed on a race body.
castlemist_add_test(armor
    SOURCES test_armor_sets.cpp test_armor_set_assembly.cpp test_armor_dress.cpp test_armor_wardrobe_look.cpp test_armor_npc_look.cpp test_armor_stand_figure.cpp test_armor_guild_emblem_dat.cpp
    DEPS    castlemist::armor castlemist::db ext::json)
set_tests_properties(armor PROPERTIES TIMEOUT 900)

castlemist_add_test(fx
    SOURCES test_fx.cpp
    DEPS    castlemist::fx)

castlemist_add_test(fxsim
    SOURCES test_fxsim.cpp
    DEPS    castlemist::fxsim ext::json)

castlemist_add_test(skillfx
    SOURCES test_skillfx.cpp test_skillfx_emotes.cpp test_skill_book.cpp test_skill_bars.cpp test_creature_fight.cpp
    DEPS    castlemist::skillfx ext::json ext::stb)
# R1 (2026-12-04): skillfx-export's pairing routing and stored-table reading through gw2dat_cli itself.
# --dry-run stops before the dat loads, so these need no Gw2.dat. The skillfx test writes the table
# (sfx::pairings_table, what evtc-pairs prints) that skillfx_cli_table_apply reads back.
set(_cm_sfx_dir "${CMAKE_BINARY_DIR}/skillfx_cli")
target_compile_definitions(cm_test_skillfx PRIVATE CM_SKILLFX_CLI_TABLE="${_cm_sfx_dir}/table.json"
                                                   CM_SKILLFX_CLI_DIR="${_cm_sfx_dir}")
set_tests_properties(skillfx PROPERTIES FIXTURES_SETUP skillfx_table)
if (CASTLEMIST_BUILD_TOOLS)
    # world-export reads --homestead first, with --out as well (it was ignored there without a word).
    file(WRITE "${CMAKE_BINARY_DIR}/homestead_cli/foreign.xml" "<recipes/>\n")
    file(WRITE "${CMAKE_BINARY_DIR}/homestead_cli/layout.xml"
        "<Decorations version=\"1\" mapId=\"1558\"><prop id=\"1\" pos=\"0 0 0\" rot=\"0 0 0\"/></Decorations>\n")
    set(_cm_home "$<TARGET_FILE:gw2dat_cli>" world-export --dat "${CMAKE_BINARY_DIR}/homestead_cli/none.dat" --file-id 1
        --template "${CMAKE_BINARY_DIR}/homestead_cli/none.json")
    foreach (_cm_to out out-dir)
        castlemist_add_checked_test(homestead_cli_${_cm_to}_reads_the_layout EXIT 1 COMMAND ${_cm_home}
            --${_cm_to} "${CMAKE_BINARY_DIR}/homestead_cli/x" --homestead "${CMAKE_BINARY_DIR}/homestead_cli/foreign.xml")
        set_tests_properties(homestead_cli_${_cm_to}_reads_the_layout PROPERTIES
            PASS_REGULAR_EXPRESSION "--homestead: This is not a homestead or guild hall layout")
    endforeach()
    castlemist_add_checked_test(homestead_cli_out_has_no_name EXIT 1 COMMAND ${_cm_home} --out "${CMAKE_BINARY_DIR}/homestead_cli/x"
        --homestead "${CMAKE_BINARY_DIR}/homestead_cli/layout.xml" --homestead-name x)
    set_tests_properties(homestead_cli_out_has_no_name PROPERTIES PASS_REGULAR_EXPRESSION "--homestead-name needs --out-dir")
    castlemist_add_checked_test(homestead_cli_only_needs_a_layout EXIT 1 COMMAND ${_cm_home} --out "${CMAKE_BINARY_DIR}/homestead_cli/x"
        --homestead-only)
    set_tests_properties(homestead_cli_only_needs_a_layout PROPERTIES PASS_REGULAR_EXPRESSION "--homestead-only needs --homestead")
    # --outfit says what it needs, before any archive is read. No --dat: one that does not open is the first error.
    file(WRITE "${CMAKE_BINARY_DIR}/outfit_cli/m.json"
        "{\"version\":1,\"name\":\"t\",\"race\":\"Human\",\"gender\":\"Female\",\"profession\":\"\",\"level\":80,\"tab\":{\"id\":1,\"name\":\"\"},\"pieces\":[]}
")
    set(_cm_outfit "$<TARGET_FILE:gw2dat_cli>" character-export --manifest "${CMAKE_BINARY_DIR}/outfit_cli/m.json"
        --cmap "${CMAKE_BINARY_DIR}/outfit_cli/none.bin" --out "${CMAKE_BINARY_DIR}/outfit_cli/out")
    castlemist_add_checked_test(outfit_cli_needs_the_content_map EXIT 1 COMMAND ${_cm_outfit} --outfit 17)
    set_tests_properties(outfit_cli_needs_the_content_map PROPERTIES
        PASS_REGULAR_EXPRESSION "--outfit needs the content map: pass --index or --cmap")
    castlemist_add_checked_test(outfit_cli_helm_needs_an_outfit EXIT 1 COMMAND ${_cm_outfit} --no-outfit-helm)
    set_tests_properties(outfit_cli_helm_needs_an_outfit PROPERTIES PASS_REGULAR_EXPRESSION "--no-outfit-helm needs --outfit")
    file(WRITE "${_cm_sfx_dir}/pairs_only.json"
        "{\"ok\":true,\"pairs\":[{\"skill\":41258,\"name\":\"x\",\"count\":2,\"guid\":\"202122232425262728292a2b2c2d2e2f\",\"on_other\":0}]}
")
    file(WRITE "${_cm_sfx_dir}/bad_skill.json"
        "{\"pairs\":[{\"skill\":4294967297,\"count\":2,\"guid\":\"202122232425262728292a2b2c2d2e2f\"}]}
")
    # Each through castlemist_add_checked_test: exit 0 for a result, 1 for an {"ok":false} error.
    set(_cm_sfx "$<TARGET_FILE:gw2dat_cli>" skillfx-export --seed 41258 --out "${_cm_sfx_dir}/out" --dry-run)
    castlemist_add_checked_test(skillfx_cli_logs_mean_apply EXIT 0 COMMAND ${_cm_sfx} --logs "${_cm_sfx_dir}")
    set_tests_properties(skillfx_cli_logs_mean_apply PROPERTIES
        PASS_REGULAR_EXPRESSION "\"pairings\":\"apply\",\"source\":\"logs\"")
    castlemist_add_checked_test(skillfx_cli_off_ignores_logs EXIT 0 COMMAND ${_cm_sfx} --pairings off --logs "${_cm_sfx_dir}")
    set_tests_properties(skillfx_cli_off_ignores_logs PROPERTIES
        PASS_REGULAR_EXPRESSION "\"pairings\":\"off\",\"source\":\"none\"")
    castlemist_add_checked_test(skillfx_cli_table_apply EXIT 0 COMMAND ${_cm_sfx} --pairings-file "${_cm_sfx_dir}/table.json")
    set_tests_properties(skillfx_cli_table_apply PROPERTIES FIXTURES_REQUIRED skillfx_table
        PASS_REGULAR_EXPRESSION "\"pairings\":\"apply\",\"source\":\"pairings-file\",\"table\":{\"log_names\":1,\"observed_effects\":4,\"observed_effects_complete\":true,\"origin\":\"pairings-file\",\"pairs\":2}")
    castlemist_add_checked_test(skillfx_cli_pairs_only_table EXIT 0
             COMMAND ${_cm_sfx} --pairings validate --pairings-file "${_cm_sfx_dir}/pairs_only.json")
    set_tests_properties(skillfx_cli_pairs_only_table PROPERTIES
        PASS_REGULAR_EXPRESSION "\"pairings\":\"validate\",\"source\":\"pairings-file\",\"table\":{\"log_names\":0,\"observed_effects\":0,\"observed_effects_complete\":false,")
    castlemist_add_checked_test(skillfx_cli_table_rejects_bad_value EXIT 1
             COMMAND ${_cm_sfx} --pairings apply --pairings-file "${_cm_sfx_dir}/bad_skill.json")
    set_tests_properties(skillfx_cli_table_rejects_bad_value PROPERTIES
        PASS_REGULAR_EXPRESSION "\"error\":\"--pairings-file: pairings file: pair 0: .*skill.* is out of range [(]0[.][.]4294967295[)]: 4294967297\",\"ok\":false")
    # R3: the real commands end to end on the synthetic pack and log cm_test_skillfx writes (--packs-dir: no
    # dat, no network): evtc-pairs --out, then apply and validate from the raw logs and from the stored table.
    add_test(NAME skillfx_cli_round_trip
             COMMAND "${CMAKE_COMMAND}" "-DCLI=$<TARGET_FILE:gw2dat_cli>" "-DDIR=${_cm_sfx_dir}"
                     -P "${PROJECT_SOURCE_DIR}/tests/skillfx_cli_round_trip.cmake")
    set_tests_properties(skillfx_cli_round_trip PROPERTIES FIXTURES_REQUIRED skillfx_table)
    # R5: cross-pack refs on packs whose base ids do not follow their fileIds (cntc_manifest.json), and the
    # manifest's checks; --packs-dir with --dat or --index is an error for both commands, dry run included.
    add_test(NAME skillfx_cli_multi_pack
             COMMAND "${CMAKE_COMMAND}" "-DCLI=$<TARGET_FILE:gw2dat_cli>" "-DDIR=${_cm_sfx_dir}"
                     -P "${PROJECT_SOURCE_DIR}/tests/skillfx_cli_multi_pack.cmake")
    set_tests_properties(skillfx_cli_multi_pack PROPERTIES FIXTURES_REQUIRED skillfx_table)
    castlemist_add_checked_test(skillfx_cli_packs_need_manifest EXIT 1
             COMMAND "$<TARGET_FILE:gw2dat_cli>" skillfx-export --packs-dir "${_cm_sfx_dir}/packs_no_manifest" --seed 41258
                     --out "${_cm_sfx_dir}/out_no_manifest")
    set_tests_properties(skillfx_cli_packs_need_manifest PROPERTIES FIXTURES_REQUIRED skillfx_table
        PASS_REGULAR_EXPRESSION "\"error\":\"--packs-dir: no cntc_manifest.json")
    castlemist_add_checked_test(skillfx_cli_packs_manifest_size EXIT 1
             COMMAND "$<TARGET_FILE:gw2dat_cli>" skillfx-export --packs-dir "${_cm_sfx_dir}/packs_bad_size" --seed 41258
                     --out "${_cm_sfx_dir}/out_bad_size")
    set_tests_properties(skillfx_cli_packs_manifest_size PROPERTIES FIXTURES_REQUIRED skillfx_table
        PASS_REGULAR_EXPRESSION "\"error\":\"--packs-dir: cntc_1.bin has [0-9]+ bytes, cntc_manifest.json says 7\"")
    # R6 SFX2: the stray-pack scan covers every u32 name (ten digits included) and canonical spelling.
    castlemist_add_checked_test(skillfx_cli_packs_stray_ten_digits EXIT 1
             COMMAND "$<TARGET_FILE:gw2dat_cli>" skillfx-export --packs-dir "${_cm_sfx_dir}/packs_stray10" --seed 41258
                     --out "${_cm_sfx_dir}/out_stray10")
    set_tests_properties(skillfx_cli_packs_stray_ten_digits PROPERTIES FIXTURES_REQUIRED skillfx_table
        PASS_REGULAR_EXPRESSION "\"error\":\"--packs-dir: cntc_1000000000.bin is not in cntc_manifest.json\"")
    castlemist_add_checked_test(skillfx_cli_packs_stray_leading_zero EXIT 1
             COMMAND "$<TARGET_FILE:gw2dat_cli>" skillfx-export --packs-dir "${_cm_sfx_dir}/packs_stray_zero" --seed 41258
                     --out "${_cm_sfx_dir}/out_stray_zero")
    set_tests_properties(skillfx_cli_packs_stray_leading_zero PROPERTIES FIXTURES_REQUIRED skillfx_table
        PASS_REGULAR_EXPRESSION "\"error\":\"--packs-dir: cntc_01.bin is not in cntc_manifest.json\"")
    castlemist_add_checked_test(skillfx_cli_packs_with_dat EXIT 1
             COMMAND ${_cm_sfx} --packs-dir "${_cm_sfx_dir}/packs" --dat missing.dat)
    set_tests_properties(skillfx_cli_packs_with_dat PROPERTIES
        PASS_REGULAR_EXPRESSION "\"error\":\"--packs-dir replaces --dat and --index; pass one source\",\"ok\":false")
    castlemist_add_checked_test(skillfx_cli_pairs_packs_with_index EXIT 1
             COMMAND "$<TARGET_FILE:gw2dat_cli>" evtc-pairs --packs-dir "${_cm_sfx_dir}/packs" --index missing.db --seed 41258
                     --logs "${_cm_sfx_dir}/logs")
    set_tests_properties(skillfx_cli_pairs_packs_with_index PROPERTIES
        PASS_REGULAR_EXPRESSION "\"error\":\"--packs-dir replaces --dat and --index; pass one source\",\"ok\":false")
    castlemist_add_checked_test(skillfx_cli_validate_needs_source EXIT 1 COMMAND ${_cm_sfx} --pairings validate)
    set_tests_properties(skillfx_cli_validate_needs_source PROPERTIES
        PASS_REGULAR_EXPRESSION "\"error\":\"--pairings validate[|]apply needs --logs DIR or --pairings-file FILE\",\"ok\":false")
endif()

castlemist_add_test(exportgltf
    SOURCES test_exportgltf_writer.cpp test_exportgltf_vrchat.cpp test_exportgltf_sky.cpp
            test_exportgltf_world.cpp test_exportgltf_world_decals.cpp test_exportgltf_write_atomic.cpp test_world_audio.cpp
            test_exportgltf_unity.cpp test_exportgltf_sound_bone.cpp test_exportgltf_humanoid.cpp
            test_exportgltf_png.cpp test_exportgltf_far_copies.cpp test_exportgltf_print.cpp test_exportgltf_simple_obj.cpp test_exportgltf_world_piece.cpp
    DEPS    castlemist::exportgltf ext::json ext::stb
    PRIVATE_HEADERS "${PROJECT_SOURCE_DIR}/src/exportgltf")
target_compile_definitions(cm_test_exportgltf PRIVATE CM_SOURCE_DIR="${PROJECT_SOURCE_DIR}"
    CM_TEST_SCRATCH_DIR="${CMAKE_CURRENT_BINARY_DIR}/fs_sandbox")   # filesystem tests run under the build tree

# The world export's test fixture writer (sub-project 4): cm_world_export_fixture
# <dir> [--probe-only] writes probe.glb only, or (default) the whole synthetic
# export (tests/world_export_synthetic.h) into <dir> for the Blender ctests below.
add_executable(cm_world_export_fixture tools/world_export_fixture.cpp)
target_link_libraries(cm_world_export_fixture PRIVATE castlemist::exportgltf)
castlemist_link_runtime(cm_world_export_fixture)
set_target_properties(cm_world_export_fixture PROPERTIES FOLDER "castlemist/tests")

# The research export's fixture writer (G2-T10): cm_research_fixture <dir> [--metres]
# writes the synthetic character's research .glb, its sidecar and expected.json
# (tests/research_synthetic.h) for the Blender research ctests below.
add_executable(cm_research_fixture tools/research_fixture.cpp)
target_link_libraries(cm_research_fixture PRIVATE castlemist::ripper castlemist::character ext::json)
castlemist_link_runtime(cm_research_fixture)
set_target_properties(cm_research_fixture PROPERTIES FOLDER "castlemist/tests")

# cm_granny_animhash: the Granny decoder's real-data equivalence harness (N7, R19 M5).
# Development tooling, never shipped and not part of gw2dat_cli (decision N5); see
# tests/tools/granny_animhash.cpp. Its argument checks run before the archive is
# opened, so the cases below need no Gw2.dat. Each is a usage error (exit 2), checked
# through castlemist_add_checked_test so a wrong exit code cannot pass on the message.
add_executable(cm_granny_animhash tools/granny_animhash.cpp)
target_link_libraries(cm_granny_animhash PRIVATE castlemist::native ext::json)
castlemist_link_runtime(cm_granny_animhash)
set_target_properties(cm_granny_animhash PROPERTIES FOLDER "castlemist/tests")
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/animhash_bad_ids.txt" "65\n3559\n-4500\n")
foreach(_case IN ITEMS "step0;--step;0;--step must be at least 1"
                       "stepsign;--step;-1;--step \"-1\" is not a plain unsigned decimal"
                       "noids;--ids;${CMAKE_CURRENT_BINARY_DIR}/animhash_no_such_file.txt;cannot read --ids file"
                       "badids;--ids;${CMAKE_CURRENT_BINARY_DIR}/animhash_bad_ids.txt;line 3")
    list(GET _case 0 _name)
    list(GET _case 1 _flag)
    list(GET _case 2 _value)
    list(GET _case 3 _expect)
    castlemist_add_checked_test(granny_animhash_args_${_name} EXIT 2
        COMMAND "$<TARGET_FILE:cm_granny_animhash>" --dat no_such.dat --template no_such.json ${_flag} ${_value})
    set_tests_properties(granny_animhash_args_${_name} PROPERTIES
        PASS_REGULAR_EXPRESSION "${_expect}" FAIL_REGULAR_EXPRESSION "cannot load --dat" TIMEOUT 60)
endforeach()

# character-assemble refuses invalid mode combinations before it opens the dat (R3).
if (CASTLEMIST_BUILD_TOOLS)  # gw2dat_cli (tools/ is added after tests/)
    add_test(NAME cli_content_names
             COMMAND "${CMAKE_COMMAND}" -DCLI=$<TARGET_FILE:gw2dat_cli>
                     -DDIR=${CMAKE_BINARY_DIR}/tests/fs_sandbox/cli_content_names
                     -P "${PROJECT_SOURCE_DIR}/tests/cli/content_names.cmake")
    set_tests_properties(cli_content_names PROPERTIES TIMEOUT 60)
    add_test(NAME cli_gen_template
             COMMAND "${CMAKE_COMMAND}" -DCLI=$<TARGET_FILE:gw2dat_cli>
                     -DDIR=${CMAKE_BINARY_DIR}/tests/fs_sandbox/cli_gen_template
                     -P "${PROJECT_SOURCE_DIR}/tests/cli/gen_template.cmake")
    set_tests_properties(cli_gen_template PROPERTIES TIMEOUT 60)
    castlemist_add_checked_test(cli_wiki EXIT 0
             COMMAND "${CMAKE_COMMAND}" -DCLI=$<TARGET_FILE:gw2dat_cli>
                     -DANSWERS=${PROJECT_SOURCE_DIR}/tests/data/wiki/answers.json
                     -P "${PROJECT_SOURCE_DIR}/tests/cli/wiki.cmake")
    set_tests_properties(cli_wiki PROPERTIES
        PASS_REGULAR_EXPRESSION "WIKI OK" FAIL_REGULAR_EXPRESSION "WIKI FAIL" TIMEOUT 60)
    castlemist_add_checked_test(cli_character_assemble_modes EXIT 0
             COMMAND "${CMAKE_COMMAND}" -DCLI=$<TARGET_FILE:gw2dat_cli>
                     -DDIR=${CMAKE_BINARY_DIR}/cli_character_assemble_modes
                     -P "${PROJECT_SOURCE_DIR}/tests/cli/character_assemble_modes.cmake")
    set_tests_properties(cli_character_assemble_modes PROPERTIES
        PASS_REGULAR_EXPRESSION "MODES OK" FAIL_REGULAR_EXPRESSION "MODES FAIL" TIMEOUT 300)
    # KEY1: the protected API key store through the CLI (keys, --key-name, --plain-keys), in a
    # scratch folder given by CASTLEMIST_KEY_DIR; synthetic keys, offline.
    castlemist_add_checked_test(cli_keys_store EXIT 0
             COMMAND "${CMAKE_COMMAND}" -DCLI=$<TARGET_FILE:gw2dat_cli>
                     -DDIR=${CMAKE_BINARY_DIR}/tests/fs_sandbox/cli_keys_store
                     -P "${PROJECT_SOURCE_DIR}/tests/cli/keys_store.cmake")
    set_tests_properties(cli_keys_store PROPERTIES
        PASS_REGULAR_EXPRESSION "KEYS OK" FAIL_REGULAR_EXPRESSION "KEYS FAIL" TIMEOUT 300)
    # U3: --unity-project reuses Castlemist's earlier export only with --replace (no Gw2.dat needed).
    castlemist_add_checked_test(cli_unity_replace EXIT 0
             COMMAND "${CMAKE_COMMAND}" -DCLI=$<TARGET_FILE:gw2dat_cli>
                     -DDIR=${CMAKE_BINARY_DIR}/tests/fs_sandbox/cli_unity_replace
                     -P "${PROJECT_SOURCE_DIR}/tests/cli/unity_replace.cmake")
    set_tests_properties(cli_unity_replace PROPERTIES
        PASS_REGULAR_EXPRESSION "UNITY OK" FAIL_REGULAR_EXPRESSION "UNITY FAIL" TIMEOUT 120)
endif()

add_test(NAME world_fixture_probe
         COMMAND cm_world_export_fixture "${CMAKE_BINARY_DIR}/world_probe" --probe-only)
set_tests_properties(world_fixture_probe PROPERTIES FIXTURES_SETUP world_probe)

# The full synthetic export, which the Blender and the Python checks below both read.
# Registered unconditionally: a test that requires the world_fixture fixture must never
# be left without its setup (with Blender found and Python missing, it used to be).
add_test(NAME world_fixture_export
         COMMAND cm_world_export_fixture "${CMAKE_BINARY_DIR}/world_fixture")
set_tests_properties(world_fixture_export PROPERTIES
    FIXTURES_SETUP world_fixture RESOURCE_LOCK world_fixture)

# Headless Blender checks of the world export (spec D6 "Blender", "Frame probe";
# label `blender`). castlemist_world.py needs Blender 4.1 or newer (Mesh.corner_normals),
# so older versions are refused here. Blender is looked up in $ENV{BLENDER} (the
# blender.exe path), then PATH, then the newest "Blender Foundation/Blender <v>"
# under Program Files; with none of 4.1+ the tests are not added.
set(_cm_blender_hints "")
if (DEFINED ENV{BLENDER} AND EXISTS "$ENV{BLENDER}")
    get_filename_component(_cm_blender_env_dir "$ENV{BLENDER}" DIRECTORY)
    list(APPEND _cm_blender_hints "${_cm_blender_env_dir}")
endif()
file(GLOB _cm_blender_dirs "C:/Program Files/Blender Foundation/Blender *")
list(SORT _cm_blender_dirs COMPARE NATURAL ORDER DESCENDING)
find_program(CASTLEMIST_BLENDER NAMES blender blender.exe HINTS ${_cm_blender_hints} PATHS ${_cm_blender_dirs})
set(_cm_blender_ok OFF)
if (CASTLEMIST_BLENDER)
    execute_process(COMMAND "${CASTLEMIST_BLENDER}" --version OUTPUT_VARIABLE _cm_blender_ver
                    ERROR_QUIET TIMEOUT 120 RESULT_VARIABLE _cm_blender_rc)
    string(REGEX MATCH "Blender ([0-9]+)\\.([0-9]+)" _cm_blender_m "${_cm_blender_ver}")
    if (_cm_blender_m AND "${CMAKE_MATCH_1}.${CMAKE_MATCH_2}" VERSION_GREATER_EQUAL 4.1)
        set(_cm_blender_ok ON)
        message(STATUS "Blender ${CMAKE_MATCH_1}.${CMAKE_MATCH_2} for the world-export tests: ${CASTLEMIST_BLENDER}")
        castlemist_gate_input(blender "${CASTLEMIST_BLENDER} (${_cm_blender_m})")
    else()
        message(STATUS "Blender at ${CASTLEMIST_BLENDER} is not 4.1 or newer ('${_cm_blender_m}'); Blender tests skipped")
        castlemist_gate_omit("Blender tests (label blender)"
            "Blender at ${CASTLEMIST_BLENDER} is not 4.1 or newer ('${_cm_blender_m}')")
    endif()
else()
    message(STATUS "Blender not found (set BLENDER to blender.exe); Blender tests skipped")
    castlemist_gate_omit("Blender tests (label blender)" "Blender not found (set BLENDER to blender.exe)")
endif()
if (_cm_blender_ok)
    set(_cm_world_py "${PROJECT_SOURCE_DIR}/tools/blender/castlemist_world.py")
    set(_cm_check_fbx "${PROJECT_SOURCE_DIR}/tests/blender/check_fbx.py")
    set(_cm_blender -b --factory-startup -P)
    castlemist_add_checked_test(blender_fbx_links EXIT 0
             COMMAND "${CASTLEMIST_BLENDER}" -b --factory-startup --python-exit-code 1
                     -P "${PROJECT_SOURCE_DIR}/tests/blender/check_fbx_links.py" -- "${_cm_world_py}")
    set_tests_properties(blender_fbx_links PROPERTIES LABELS blender TIMEOUT 120)
    castlemist_add_checked_test(blender_probe_glb EXIT 0
             COMMAND "${CASTLEMIST_BLENDER}" ${_cm_blender} "${_cm_world_py}"
                     -- --check-probe "${CMAKE_BINARY_DIR}/world_probe/probe.glb")
    # One Blender session: convert the probe, then check the .fbx.
    castlemist_add_checked_test(blender_probe_fbx EXIT 0
             COMMAND "${CASTLEMIST_BLENDER}" ${_cm_blender} "${_cm_world_py}"
                     -- --to-fbx "${CMAKE_BINARY_DIR}/world_probe"
                        --check-probe "${CMAKE_BINARY_DIR}/world_probe/probe.fbx")
    set_tests_properties(blender_probe_glb blender_probe_fbx PROPERTIES
        FIXTURES_REQUIRED world_probe
        PASS_REGULAR_EXPRESSION "PROBE .* negScale=0 OK"
        FAIL_REGULAR_EXPRESSION "PROBE .* FAIL|Traceback"
        TIMEOUT 300
        LABELS blender
        RESOURCE_LOCK world_probe)

    # The skinned probe (Task 11): an armature model, as the world export writes
    # one, through the same bake and FBX step as every model.
    add_test(NAME world_fixture_skinned_probe
             COMMAND cm_world_export_fixture "${CMAKE_BINARY_DIR}/skinned_probe" --skinned-probe)
    set_tests_properties(world_fixture_skinned_probe PROPERTIES
        FIXTURES_SETUP skinned_probe RESOURCE_LOCK skinned_probe)
    castlemist_add_checked_test(blender_skinned_probe_glb EXIT 0
             COMMAND "${CASTLEMIST_BLENDER}" ${_cm_blender} "${_cm_world_py}"
                     -- --check-skinned-probe "${CMAKE_BINARY_DIR}/skinned_probe/skinned_probe.glb")
    castlemist_add_checked_test(blender_skinned_probe_fbx EXIT 0
             COMMAND "${CASTLEMIST_BLENDER}" ${_cm_blender} "${_cm_world_py}"
                     -- --to-fbx "${CMAKE_BINARY_DIR}/skinned_probe"
                        --check-skinned-probe "${CMAKE_BINARY_DIR}/skinned_probe/skinned_probe.fbx")
    set_tests_properties(blender_skinned_probe_glb blender_skinned_probe_fbx PROPERTIES
        FIXTURES_REQUIRED skinned_probe
        PASS_REGULAR_EXPRESSION "SKINNED_PROBE .* negScale=0 OK"
        FAIL_REGULAR_EXPRESSION "SKINNED_PROBE .* FAIL|Traceback"
        TIMEOUT 300
        LABELS blender
        RESOURCE_LOCK skinned_probe)

    castlemist_add_checked_test(blender_relative_path EXIT 0
             COMMAND "${CASTLEMIST_BLENDER}" ${_cm_blender} "${PROJECT_SOURCE_DIR}/tests/blender/check_relative_path.py"
                     -- "${PROJECT_SOURCE_DIR}/tools/blender/castlemist_vrchat.py" "${CMAKE_CURRENT_BINARY_DIR}/relative_path")
    set_tests_properties(blender_relative_path PROPERTIES
        PASS_REGULAR_EXPRESSION "RELATIVE PATH OK" LABELS blender TIMEOUT 120)

    # A model with no clips, skinned to a scaled joint (map 506592's rocks): its
    # .fbx mesh is at glTF size without the rig, as Unity's None import shows it.
    castlemist_add_checked_test(blender_static_skin_fbx EXIT 0
             COMMAND "${CASTLEMIST_BLENDER}" ${_cm_blender} "${PROJECT_SOURCE_DIR}/tests/blender/check_static_skin.py"
                     -- "${_cm_world_py}" "${CMAKE_BINARY_DIR}/static_skin")
    set_tests_properties(blender_static_skin_fbx PROPERTIES
        PASS_REGULAR_EXPRESSION "STATIC_SKIN .* OK"
        FAIL_REGULAR_EXPRESSION "STATIC_SKIN .* FAIL|Traceback"
        TIMEOUT 300
        LABELS blender)

    # The importer on the full synthetic export (spec "Testing", Blender).
    castlemist_add_checked_test(blender_world_import EXIT 0
             COMMAND "${CASTLEMIST_BLENDER}" ${_cm_blender} "${_cm_world_py}"
                     -- --import "${CMAKE_BINARY_DIR}/world_fixture" --verify)
    castlemist_add_checked_test(blender_world_import_scaled EXIT 0
             COMMAND "${CASTLEMIST_BLENDER}" ${_cm_blender} "${_cm_world_py}"
                     -- --import "${CMAKE_BINARY_DIR}/world_fixture" --scale 0.0254 --no-colliders --verify)
    # 4 props; foliage (world-foliage D8): one geometry-nodes object per (cell, model), 4 records.
    # FOLIAGE_MATRIX_MAX_ERR below 1e-4 (%.3g prints 0, or d.dde-05 and smaller). Task 15d: the three models'
    # materials are two Blender materials (102 and 103 share one key), LOD levels and the clip copy included.
    set_tests_properties(blender_world_import blender_world_import_scaled PROPERTIES
        PASS_REGULAR_EXPRESSION "INSTANCES 4.*FOLIAGE_OBJECTS 2.*FOLIAGE_KEPT 4.*FOLIAGE_INSTANCES 4.*FOLIAGE_MATRIX_MAX_ERR (0|[0-9.]+e-(0[5-9]|[1-9][0-9]))[^0-9.e].*MATERIALS keys=2 materials=2 slots=10.*VERIFY OK")
    # Density 0.5 keeps 3 of the 4 records (both colliders and grass placement 1; the validator's plan says the same);
    # Foliage "colliders" draws only the 2 collider records.
    castlemist_add_checked_test(blender_world_import_density EXIT 0
             COMMAND "${CASTLEMIST_BLENDER}" ${_cm_blender} "${_cm_world_py}"
                     -- --import "${CMAKE_BINARY_DIR}/world_fixture" --foliage-density 0.5 --verify)
    set_tests_properties(blender_world_import_density PROPERTIES
        PASS_REGULAR_EXPRESSION "FOLIAGE_KEPT 3.*VERIFY OK")
    castlemist_add_checked_test(blender_world_import_colliders EXIT 0
             COMMAND "${CASTLEMIST_BLENDER}" ${_cm_blender} "${_cm_world_py}"
                     -- --import "${CMAKE_BINARY_DIR}/world_fixture" --foliage colliders --verify)
    set_tests_properties(blender_world_import_colliders PROPERTIES
        PASS_REGULAR_EXPRESSION "FOLIAGE_INSTANCES 2.*VERIFY OK")
    castlemist_add_checked_test(blender_world_import_extras EXIT 0
             COMMAND "${CASTLEMIST_BLENDER}" ${_cm_blender} "${PROJECT_SOURCE_DIR}/tests/blender/check_world_extras.py"
                     -- "${_cm_world_py}" "${CMAKE_BINARY_DIR}/world_fixture" "${CMAKE_BINARY_DIR}/world_extras")
    set_tests_properties(blender_world_import_extras PROPERTIES PASS_REGULAR_EXPRESSION "EXTRAS OK")
    # Each file is loaded into a scene that shows nothing, so a big map does not slow down as it fills up.
    castlemist_add_checked_test(blender_world_import_load EXIT 0
             COMMAND "${CASTLEMIST_BLENDER}" ${_cm_blender} "${PROJECT_SOURCE_DIR}/tests/blender/check_import_load.py"
                     -- "${_cm_world_py}" "${CMAKE_BINARY_DIR}/world_fixture" "${CMAKE_BINARY_DIR}/world_load")
    set_tests_properties(blender_world_import_load PROPERTIES PASS_REGULAR_EXPRESSION "LOAD OK")
    # Review I3: --to-fbx alone records the .fbx files in the manifest (no gw2dat_cli needed).
    castlemist_add_checked_test(blender_to_fbx_manifest EXIT 0
             COMMAND "${CASTLEMIST_BLENDER}" ${_cm_blender} "${_cm_world_py}"
                     -- --to-fbx "${CMAKE_BINARY_DIR}/world_fixture")
    set_tests_properties(blender_to_fbx_manifest PROPERTIES
        PASS_REGULAR_EXPRESSION "TO_FBX_MANIFEST fbxSet=5")   # probe, cell, models 101, 102, 103
    set_tests_properties(blender_world_import blender_world_import_scaled blender_world_import_extras
                         blender_world_import_load
                         blender_world_import_density blender_world_import_colliders
                         blender_to_fbx_manifest PROPERTIES
        FIXTURES_REQUIRED world_fixture
        FAIL_REGULAR_EXPRESSION "VERIFY FAIL|EXTRAS FAIL|LOAD FAIL|Traceback"
        TIMEOUT 300
        LABELS blender
        RESOURCE_LOCK world_fixture)

    # --to-fbx through ripper::convert_world_to_fbx (gw2dat_cli world-fbx), then the
    # .fbx files: the animated model keeps its clip, and the textures resolve.
    if (CASTLEMIST_BUILD_TOOLS)
        castlemist_add_checked_test(blender_world_to_fbx EXIT 0
                 COMMAND "$<TARGET_FILE:gw2dat_cli>" world-fbx --dir "${CMAKE_BINARY_DIR}/world_fixture")
        set_tests_properties(blender_world_to_fbx PROPERTIES
            FIXTURES_REQUIRED world_fixture FIXTURES_SETUP world_fbx
            PASS_REGULAR_EXPRESSION "\"fbxSet\":5,"
            TIMEOUT 600)
        castlemist_add_checked_test(blender_world_fbx_clip EXIT 0
                 COMMAND "${CASTLEMIST_BLENDER}" ${_cm_blender} "${_cm_check_fbx}"
                         -- "${CMAKE_BINARY_DIR}/world_fixture/models/102/102.fbx")
        set_tests_properties(blender_world_fbx_clip PROPERTIES PASS_REGULAR_EXPRESSION "ACTIONS .*TestClip")
        castlemist_add_checked_test(blender_world_fbx_textures EXIT 0
                 COMMAND "${CASTLEMIST_BLENDER}" ${_cm_blender} "${_cm_check_fbx}"
                         -- "${CMAKE_BINARY_DIR}/world_fixture/models/101/101.fbx")
        set_tests_properties(blender_world_fbx_textures PROPERTIES
            PASS_REGULAR_EXPRESSION "IMAGES 1 missing=0.*NEGSCALE 0 INWARD 0")
        set_tests_properties(blender_world_fbx_clip blender_world_fbx_textures PROPERTIES
            FIXTURES_REQUIRED "world_fixture;world_fbx")
        set_tests_properties(blender_world_to_fbx blender_world_fbx_clip blender_world_fbx_textures PROPERTIES
            FAIL_REGULAR_EXPRESSION "Traceback"
            TIMEOUT 600
            LABELS blender
            RESOURCE_LOCK world_fixture)
    endif()

    # G2-T10 research export: cm_research_fixture writes the synthetic edge-case
    # character (tests/research_synthetic.h) through ripper::write_research_export, GW2
    # units and metres; check_research.py imports it with castlemist_research.py, saves
    # the .blend, reopens it and checks rig, actionpoints, actions, stance/loop, the zero
    # pose, every packed map and the privacy sentinels against expected.json, all by
    # glTF index.
    foreach(_cm_rs IN ITEMS gw2 metres)
        set(_cm_rs_dir "${CMAKE_BINARY_DIR}/research_fixture_${_cm_rs}")
        set(_cm_rs_flag "")
        if (_cm_rs STREQUAL "metres")
            set(_cm_rs_flag --metres)
        endif()
        add_test(NAME research_fixture_${_cm_rs} COMMAND cm_research_fixture "${_cm_rs_dir}" ${_cm_rs_flag})
        set_tests_properties(research_fixture_${_cm_rs} PROPERTIES
            FIXTURES_SETUP research_${_cm_rs} RESOURCE_LOCK research_${_cm_rs})
        castlemist_add_checked_test(blender_research_import_${_cm_rs} EXIT 0
                 COMMAND "${CASTLEMIST_BLENDER}" ${_cm_blender} "${PROJECT_SOURCE_DIR}/tests/blender/check_research.py"
                         -- "${PROJECT_SOURCE_DIR}/tools/blender/castlemist_research.py" "${_cm_rs_dir}")
        # A source archive has no Git checkout for the Blender script to query.
        set_property(TEST blender_research_import_${_cm_rs} APPEND PROPERTY ENVIRONMENT
            "CASTLEMIST_TEST_ARCHIVE_COMMIT=${CASTLEMIST_ARCHIVE_COMMIT}")
        # The same fixture with a foreign sidecar hash, an unsupported version and a .glb
        # changed after export: each must stop the script before the scene is touched.
        castlemist_add_checked_test(blender_research_reject_${_cm_rs} EXIT 0
                 COMMAND "${CASTLEMIST_BLENDER}" ${_cm_blender} "${PROJECT_SOURCE_DIR}/tests/blender/check_research.py"
                         -- "${PROJECT_SOURCE_DIR}/tools/blender/castlemist_research.py" "${_cm_rs_dir}" reject)
        set_tests_properties(blender_research_import_${_cm_rs} blender_research_reject_${_cm_rs} PROPERTIES
            FIXTURES_REQUIRED research_${_cm_rs}
            RESOURCE_LOCK research_${_cm_rs}
            PASS_REGULAR_EXPRESSION "RESEARCH OK"
            FAIL_REGULAR_EXPRESSION "Traceback;RESEARCH FAIL"
            TIMEOUT 300
            LABELS blender)
    endforeach()
endif()

# Dependency-free manifest validator and Unity dry run (tools/world/validate_manifest.py)
# on the full synthetic export (world_fixture_export, above). It rewrites <build>/world_fixture,
# so these share the world_fixture lock with the Blender checks.
find_program(CASTLEMIST_PYTHON NAMES python python3)
if (NOT CASTLEMIST_PYTHON)
    castlemist_gate_omit("Python tests (world_manifest_*, perf_*, amat_twins_fresh, kb_*, ida_safe_io, make_vpm, unity_shader_textures, gw2dat_ids, gw2index_path, cli_texture_index)"
        "no python or python3 on PATH")
endif()
if (CASTLEMIST_PYTHON)
    execute_process(COMMAND "${CASTLEMIST_PYTHON}" --version OUTPUT_VARIABLE _cm_py_ver ERROR_VARIABLE _cm_py_ver
                    OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_STRIP_TRAILING_WHITESPACE TIMEOUT 30)
    castlemist_gate_input(python "${CASTLEMIST_PYTHON} (${_cm_py_ver})")
    set(_cm_vm "${PROJECT_SOURCE_DIR}/tools/world/validate_manifest.py")
    castlemist_add_checked_test(world_manifest_validate EXIT 0
             COMMAND "${CASTLEMIST_PYTHON}" -I "${_cm_vm}" "${CMAKE_BINARY_DIR}/world_fixture")
    castlemist_add_checked_test(world_manifest_plan EXIT 0
             COMMAND "${CASTLEMIST_PYTHON}" -I "${_cm_vm}" "${CMAKE_BINARY_DIR}/world_fixture" --plan)
    castlemist_add_checked_test(world_manifest_selftest EXIT 0
             COMMAND "${CASTLEMIST_PYTHON}" -I "${_cm_vm}" "${CMAKE_BINARY_DIR}/world_fixture" --self-test)
    castlemist_add_checked_test(world_manifest_unit EXIT 0
             COMMAND "${CASTLEMIST_PYTHON}" -I "${PROJECT_SOURCE_DIR}/tools/world/test_validate_manifest.py"
                     "${CMAKE_BINARY_DIR}/world_fixture")
    # Unity Terrain mode (world-foliage D8): the cell's mesh terrain and its material are not built (terrainColliders=0,
    # materials 4 - 1 + the shared Nature/Terrain/Standard template; Task 15d: models 102 and 103 share one material
    # key, so 2 model materials, not 3); one tile. The collider tree (bit 3) is a Terrain
    # tree, the geometry-only collider stays a prefab instance. The two grass records (model 103, terrainDetail) are
    # details: (-13500, 36000) and (-10500, 35500) in tile t0_0 (x0 -15360, y1 39936) fall in the 48-unit cells
    # (floor(1860/48), floor(3936/48)) = (38, 82) and (floor(4860/48), floor(4436/48)) = (101, 92): 2 non-zero texels.
    castlemist_add_checked_test(world_manifest_plan_terrain EXIT 0
             COMMAND "${CASTLEMIST_PYTHON}" -I "${_cm_vm}" "${CMAKE_BINARY_DIR}/world_fixture" --plan --mode terrain)
    castlemist_add_checked_test(world_manifest_plan_density EXIT 0
             COMMAND "${CASTLEMIST_PYTHON}" -I "${_cm_vm}" "${CMAKE_BINARY_DIR}/world_fixture" --plan --foliage-density 0.5)
    set_tests_properties(world_manifest_plan_density PROPERTIES PASS_REGULAR_EXPRESSION
        "FOLIAGE records=4 kept=3 colliders=2")
    set_tests_properties(world_manifest_validate world_manifest_plan world_manifest_plan_terrain world_manifest_plan_density world_manifest_selftest
        world_manifest_unit PROPERTIES FIXTURES_REQUIRED world_fixture RESOURCE_LOCK world_fixture TIMEOUT 120)
    set_tests_properties(world_manifest_validate PROPERTIES PASS_REGULAR_EXPRESSION "^OK")
    # G3-T2 frame-time bench: the poses schema on the Syntri seed poses, the result schema on the synthetic
    # results, and perf_compare.py / validate_perf.py unit tests. No export or C++ build needed.
    set(_cm_perf "${PROJECT_SOURCE_DIR}/tools/world")
    castlemist_add_checked_test(perf_poses_validate EXIT 0
             COMMAND "${CASTLEMIST_PYTHON}" -I "${_cm_perf}/validate_perf.py" poses "${_cm_perf}/fixtures/perf/poses.json")
    castlemist_add_checked_test(perf_result_validate EXIT 0
             COMMAND "${CASTLEMIST_PYTHON}" -I "${_cm_perf}/validate_perf.py" result
                     "${_cm_perf}/fixtures/perf/result_a.json" "${_cm_perf}/fixtures/perf/result_b.json")
    castlemist_add_checked_test(perf_compare_unit EXIT 0
             COMMAND "${CASTLEMIST_PYTHON}" -I "${_cm_perf}/test_perf_compare.py")
    # Pass/fail by exit code (validate_perf.py exits 1 on any ERROR line).
    set_tests_properties(perf_poses_validate perf_result_validate perf_compare_unit PROPERTIES TIMEOUT 60)
    # WP08: the AMAT twin table (tools/unity/Castlemist/Editor/Data/amat_twins.json) covers every id the code names
    castlemist_add_checked_test(amat_twins_fresh EXIT 0
             COMMAND "${CASTLEMIST_PYTHON}" -I "${PROJECT_SOURCE_DIR}/tools/world/amat_twins.py" --check)
    # Knowledge vault (docs/): property schema, unique ids, links and code paths (tools/kb/kb.py, docs/kb/README.md)
    castlemist_add_checked_test(kb_validate EXIT 0
             COMMAND "${CASTLEMIST_PYTHON}" -I "${PROJECT_SOURCE_DIR}/tools/kb/kb.py" validate)
    # kb.py itself on fixture vaults in temp folders (no data, docs/ untouched): schema, links, new, YAML, migrate
    castlemist_add_checked_test(kb_unit EXIT 0
             COMMAND "${CASTLEMIST_PYTHON}" -I "${PROJECT_SOURCE_DIR}/tools/kb/test_kb.py")
    # The IDA scripts' atomic JSON writes, checkpoint identity and symbol-map refresh (T02-F05, T02-F11),
    # under stub IDA modules. -B: the scripts are imported from the source tree.
    castlemist_add_checked_test(ida_safe_io EXIT 0
             COMMAND "${CASTLEMIST_PYTHON}" -I -B "${CMAKE_CURRENT_SOURCE_DIR}/tools/test_ida_safe_io.py"
                     "${PROJECT_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/fs_sandbox")
    set_tests_properties(ida_safe_io PROPERTIES PASS_REGULAR_EXPRESSION "OK ida safe io" TIMEOUT 60)
    # make_vpm.py ships no private transfer profile at any depth or letter case, in the zip or the tarball; a
    # rejected rebuild or a refused destination (folder, read-only, held open) changes nothing; it never moves or
    # deletes a file it did not make; a promotion that stops partway says which files are new, keeps its staging
    # and fails --verify until a rerun completes it (Unity 0.6.1). Synthetic packages, no repository writes.
    castlemist_add_checked_test(make_vpm EXIT 0
             COMMAND "${CASTLEMIST_PYTHON}" -I -B "${CMAKE_CURRENT_SOURCE_DIR}/tools/test_make_vpm.py"
                     "${PROJECT_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/fs_sandbox")
    set_tests_properties(make_vpm PROPERTIES PASS_REGULAR_EXPRESSION "OK make_vpm" TIMEOUT 300)
    # Every shader of the Unity package stays within Unity's 64 textures per variant: one over it crashes the editor
    # when the project is opened again (Unity loads the variant from its cache without a program).
    castlemist_add_checked_test(unity_shader_textures EXIT 0
             COMMAND "${CASTLEMIST_PYTHON}" -I -B "${CMAKE_CURRENT_SOURCE_DIR}/tools/test_shader_textures.py"
                     "${PROJECT_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/fs_sandbox")
    set_tests_properties(unity_shader_textures PROPERTIES PASS_REGULAR_EXPRESSION "OK shader texture limit" TIMEOUT 60)
    # Mesh mode, Foliage All, density 1: trees are the collider tree and the geometry-only collider; the two grass
    # (Task 15b: the three models have LOD1/LOD2, the trees are model 101, prop 1 has OVERRIDE_LOD)
    # records are 1536-unit squares (1, 1) and (3, 1) of the cell (x0 -15360, y0 33792), so 2 patches.
    set_tests_properties(world_manifest_plan PROPERTIES PASS_REGULAR_EXPRESSION
        "PLAN materials=4 prefabs=3 controllers=1 cells=1 instances=4 colliders=1 terrainColliders=1 water=1 lights=1 skybox=0 foliageTrees=2 foliagePatches=2 terrains=0 detailPrototypes=0 detailCells=0 treeInstances=0 lodPrefabs=3 lodTreePrefabs=1 lodOverrides=1")
    set_tests_properties(world_manifest_plan_terrain PROPERTIES PASS_REGULAR_EXPRESSION
        "PLAN materials=4 prefabs=3 controllers=1 cells=1 instances=4 colliders=1 terrainColliders=0 water=1 lights=1 skybox=0 foliageTrees=1 foliagePatches=0 terrains=1 detailPrototypes=1 detailCells=2 treeInstances=1 lodPrefabs=3 lodTreePrefabs=1 lodOverrides=1")
    set_tests_properties(world_manifest_selftest PROPERTIES PASS_REGULAR_EXPRESSION "SELFTEST OK")
    # gw2dat_cli resolve/lookup/sniff and the gw2dat MCP tools agree on the id rule (baseId 1-based,
    # row = baseId - 1, 0 never valid; T02-F02) over a synthetic five-row .dat built by the test.
    if (CASTLEMIST_BUILD_TOOLS)
        # -B: the test imports the MCP servers from the source tree; no __pycache__ beside them (R8-7).
        set(_gw2dat_ids_measure "")
        if (CASTLEMIST_WORLD_MEASURE)   # world_measure_terrain is built: its id parsing is checked too
            set(_gw2dat_ids_measure "$<TARGET_FILE:world_measure_terrain>")
        else()
            castlemist_gate_omit("gw2dat_ids: world_measure_terrain's id parsing" "CASTLEMIST_WORLD_MEASURE is OFF")
        endif()
        castlemist_add_checked_test(gw2dat_ids EXIT 0
                 COMMAND "${CASTLEMIST_PYTHON}" -I -B "${CMAKE_CURRENT_SOURCE_DIR}/tools/test_gw2dat_ids.py"
                         "$<TARGET_FILE:gw2dat_cli>" "${PROJECT_SOURCE_DIR}"
                         "${CMAKE_CURRENT_BINARY_DIR}/fs_sandbox"   # filesystem tests run under the build tree
                         ${_gw2dat_ids_measure})
        set_tests_properties(gw2dat_ids PROPERTIES PASS_REGULAR_EXPRESSION "OK gw2dat ids" TIMEOUT 120)
        castlemist_add_checked_test(cli_cinematic_tracks EXIT 0
                 COMMAND "${CASTLEMIST_PYTHON}" -I -B "${CMAKE_CURRENT_SOURCE_DIR}/cli/cinematic_tracks.py"
                         "$<TARGET_FILE:gw2dat_cli>" "${CMAKE_CURRENT_BINARY_DIR}/fs_sandbox")
        castlemist_add_checked_test(cli_model_template EXIT 0
                 COMMAND "${CASTLEMIST_PYTHON}" -I -B "${CMAKE_CURRENT_SOURCE_DIR}/cli/model_template.py"
                         "$<TARGET_FILE:gw2dat_cli>")
        set_tests_properties(cli_model_template PROPERTIES PASS_REGULAR_EXPRESSION "OK model template" TIMEOUT 120)
        # gw2index writes its index under the exact --out name, non-ASCII included (T09b-F12).
        castlemist_add_checked_test(gw2index_path EXIT 0
                 COMMAND "${CASTLEMIST_PYTHON}" -I -B "${CMAKE_CURRENT_SOURCE_DIR}/tools/test_gw2index_path.py"
                         "$<TARGET_FILE:gw2index>" "${PROJECT_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/fs_sandbox")
        set_tests_properties(gw2index_path PROPERTIES PASS_REGULAR_EXPRESSION "OK gw2index path" TIMEOUT 120)
        # The texture tables (texture_metadata, texture_mips) on a synthetic .dat: decoded and
        # failed textures, the incremental backfill of an index without them, a second run that
        # writes nothing, and a patch that turns a texture into something else.
        castlemist_add_checked_test(cli_texture_index EXIT 0
                 COMMAND "${CASTLEMIST_PYTHON}" -I -B "${CMAKE_CURRENT_SOURCE_DIR}/cli/texture_index.py"
                         "$<TARGET_FILE:gw2index>")
        set_tests_properties(cli_texture_index PROPERTIES PASS_REGULAR_EXPRESSION "Texture indexing tests passed"
                             TIMEOUT 120)
        # Bad input to gw2dat_cli and the MCP servers: names in other alphabets, files that are not a Gw2.dat,
        # words where a number goes, output files that cannot be written.
        castlemist_add_checked_test(cli_bad_input EXIT 0
                 COMMAND "${CASTLEMIST_PYTHON}" -I -B "${CMAKE_CURRENT_SOURCE_DIR}/cli/bad_input.py"
                         "$<TARGET_FILE:gw2dat_cli>" "${PROJECT_SOURCE_DIR}")
        set_tests_properties(cli_bad_input PROPERTIES PASS_REGULAR_EXPRESSION "OK bad input" TIMEOUT 120)
        # The command-line programs take in no windows: a helper in the wrong file once made gw2dat_cli 18 MB larger.
        # With DLL layers they ask the layers for everything, and there is nothing to see.
        if (CASTLEMIST_SHARED_LAYERS)
            castlemist_gate_omit("cli_no_windows" "CASTLEMIST_SHARED_LAYERS is ON")
        else()
            castlemist_add_checked_test(cli_no_windows EXIT 0
                     COMMAND "${CASTLEMIST_PYTHON}" -I -B "${CMAKE_CURRENT_SOURCE_DIR}/cli/no_windows.py"
                             "$<TARGET_FILE:gw2dat_cli>" "$<TARGET_FILE:gw2index>")
            set_tests_properties(cli_no_windows PROPERTIES PASS_REGULAR_EXPRESSION "OK no windows" TIMEOUT 60)
        endif()
        # A damaged, cut-off or movie-sized entry in `extract`, and check-decoders.
        castlemist_add_checked_test(cli_check_decoders EXIT 0
                 COMMAND "${CASTLEMIST_PYTHON}" -I -B "${CMAKE_CURRENT_SOURCE_DIR}/cli/check_decoders.py"
                         "$<TARGET_FILE:gw2dat_cli>")
        set_tests_properties(cli_check_decoders PROPERTIES PASS_REGULAR_EXPRESSION "OK check decoders" TIMEOUT 120)
        # gw2dat_cli's voice commands on a synthetic .dat with txtv maps, a bank index and voice banks (review R46b).
        castlemist_add_checked_test(gw2dat_audio EXIT 0
                 COMMAND "${CASTLEMIST_PYTHON}" -I -B "${CMAKE_CURRENT_SOURCE_DIR}/tools/test_gw2dat_audio.py"
                         "$<TARGET_FILE:gw2dat_cli>" "${CMAKE_CURRENT_BINARY_DIR}/fs_sandbox")
        set_tests_properties(gw2dat_audio PROPERTIES PASS_REGULAR_EXPRESSION "OK gw2dat audio" TIMEOUT 120)
    endif()
endif()

castlemist_add_test(ripper
    SOURCES test_ripper_dye.cpp test_ripper_shader_dye.cpp test_ripper_atlas.cpp test_ripper_atlas_dat.cpp test_ripper_weld.cpp test_ripper_export.cpp test_ripper_skeleton.cpp test_ripper_assemble.cpp test_ripper_face_sliders.cpp test_ripper_look.cpp test_ripper_saved_look.cpp test_ripper_infusion.cpp test_ripper_animator.cpp test_ripper_unity.cpp
            test_ripper_research.cpp test_ripper_clip_rebase.cpp test_ripper_clip_rebase_report.cpp test_ripper_blend_tree.cpp test_ripper_move.cpp test_ripper_travel_figure.cpp test_ripper_path_figure.cpp test_ripper_move_pad.cpp test_ripper_physique.cpp test_ripper_print.cpp test_ripper_guild_emblem.cpp test_ripper_worn_emblem.cpp test_ripper_skin_colours.cpp
            test_ripper_riders.cpp test_ripper_worn_live.cpp test_ripper_worn_live_dat.cpp test_ripper_left_behind_dat.cpp test_ripper_ride_marks_dat.cpp
            test_ripper_map_picture.cpp
    DEPS    castlemist::ripper castlemist::exportgltf ext::json ext::stb
    PRIVATE_HEADERS "${PROJECT_SOURCE_DIR}/src/ripper")
add_executable(cm_fake_blender fake_blender.cpp)
castlemist_link_runtime(cm_fake_blender)
set_target_properties(cm_fake_blender PROPERTIES FOLDER "castlemist/tests")
add_dependencies(cm_test_ripper cm_fake_blender)
target_compile_definitions(cm_test_ripper PRIVATE CM_FAKE_BLENDER="$<TARGET_FILE:cm_fake_blender>"
    CM_TEST_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/data")
# With GW2_TEST_DAT set, the assemble tests build animated characters from the real
# archive (about a minute each, most of it loading the race's clips). 1500 s: the Real Data
# gate at d350e55 (ctest -j 8, shared machine) took 596 s of the earlier 600.
set_tests_properties(ripper PROPERTIES TIMEOUT 1500)
# One real-data case run alone (a name filter): its fixture must not depend on another case
# having loaded the struct template first (ripper_real_data.h). Skips without GW2_TEST_DAT.
# --require-match: a filter that matches nothing fails rather than passing with zero cases.
# Pass/fail is the exit code: a PASS_REGULAR_EXPRESSION would hide the gate's unexpected-skip exit.
# REPEATS: the case also runs in the ripper entry; the gate counts it once for coverage.
castlemist_add_harness_ctest(ripper_real_data_filtered cm_test_ripper TIMEOUT 600
    ARGS --require-match export.exports_sylvari_female_warden_coat
    REPEATS export.exports_sylvari_female_warden_coat)

# test_render_gw2bgfx_order and test_render_gw2bgfx_uniforms are pure (the draw order
# rule; the uniform table and fallback on a fake device) and always built.
# test_render_gw2bgfx_reload and _bake drive the Game 1:1 surface, which a build without
# external/bgfx does not have: they are left out there, and the top-level CMakeLists
# records the omission (castlemist_gate_omit), rather than built to skip -- the Real
# Data gate fails a plain skip.
set(_cm_render_bgfx_tests "")
if (CASTLEMIST_HAVE_BGFX)
    set(_cm_render_bgfx_tests test_render_gw2bgfx_bake.cpp test_render_gw2bgfx_reload.cpp)
endif()
castlemist_add_test(render NO_CTEST
    SOURCES test_render_math.cpp test_render_preview_rig.cpp test_render_world_view.cpp
            test_render_world_materials.cpp test_render_billboard.cpp test_render_springs.cpp test_render_worn_view.cpp test_render_world_game.cpp test_render_world_game_list.cpp test_render_world_ingame.cpp
            test_render_world_sky.cpp test_render_cine_view.cpp test_render_cine_picture.cpp test_render_world_actors.cpp test_render_world_fx.cpp test_render_world_lights.cpp test_render_world_volume_lights.cpp test_render_world_shadows.cpp test_render_world_live_shadows.cpp test_render_world_lamp_shadows.cpp test_render_world_weather.cpp test_render_effects.cpp test_render_sprite_law.cpp test_render_effect_meshes.cpp test_render_scene_depth.cpp test_render_dxbc_recipe.cpp
            test_render_stage_fx.cpp test_render_world_states.cpp test_render_world_rest.cpp
            test_render_see_through.cpp test_render_full_look_dat.cpp test_render_world_markers.cpp test_render_world_ground.cpp test_render_world_changes.cpp test_render_world_night.cpp test_render_world_sky_live.cpp test_render_world_filter.cpp test_render_world_picture.cpp test_render_world_picture_view.cpp test_render_world_under_water.cpp test_render_world_place.cpp test_render_world_mirror.cpp test_render_map_wind.cpp test_render_plant_view.cpp
            test_render_dxbc_patch.cpp
            test_render_lod_view.cpp test_render_cloth.cpp test_render_reversed_twins.cpp test_render_surface_resize.cpp
            test_render_gw2bgfx_order.cpp test_render_gw2bgfx_uniforms.cpp test_render_gw2bgfx_trace.cpp
            test_render_atlas_normal.cpp test_render_character_rig.cpp test_render_shader_compile.cpp
            test_render_material_preview.cpp test_render_shader_picture.cpp
            test_render_model_view.cpp test_render_photo.cpp test_render_soft_light.cpp test_render_portrait.cpp test_render_device_release.cpp test_render_device_lost.cpp test_render_texture_span.cpp test_render_debug_colors.cpp test_render_character_camera.cpp test_render_pose_view.cpp
            test_render_collision_view.cpp test_render_world_decals.cpp test_render_world_rivers.cpp test_render_clip_run.cpp
            ${_cm_render_bgfx_tests}
    DEPS    castlemist::render
    PRIVATE_HEADERS "${PROJECT_SOURCE_DIR}/src/render")
castlemist_split_ctest(render
    world world_place,world_materials,world_game,world_picture,world_game_list,world_view,world_live_shadows,world_sky_live
    views cine_picture,effect_meshes,lod_view,photo,spring_view,billboard_view,soft_light,cine_view,plant_view)
# test_render_dxbc_recipe: synthetic D3DCompile snippets (this target already links d3dcompiler)
# and the recipe over the tests/data/amat fixtures.
target_compile_definitions(cm_test_render PRIVATE
    CM_TEST_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/data")

# test_ui_char_editor_dat drives the Character Creation editor on the Game 1:1 surface:
# like test_render_gw2bgfx_reload, only built with external/bgfx.
set(_cm_ui_bgfx_tests "")
if (CASTLEMIST_HAVE_BGFX)
    set(_cm_ui_bgfx_tests test_ui_char_editor_dat.cpp test_ui_char_dyes_dat.cpp test_ui_worn_live_dat.cpp test_ui_left_behind_dat.cpp test_ui_emote_sounds_dat.cpp)
endif()
castlemist_add_test(ui NO_CTEST
    SOURCES test_ui_layout.cpp test_ui_content_map_service.cpp test_ui_character_state.cpp test_ui_char_editor.cpp
            test_ui_char_wardrobe.cpp test_ui_char_random.cpp test_ui_char_closet.cpp
            test_ui_char_dyes.cpp test_ui_skin_finder.cpp test_ui_char_history.cpp test_ui_char_poses.cpp
            test_ui_preview_controls.cpp test_ui_character_view.cpp
            test_ui_content_links.cpp test_ui_text_names.cpp test_ui_data_status.cpp
            test_ui_map_window.cpp test_ui_map_window_sounds.cpp test_ui_cinematic_music.cpp test_ui_homestead.cpp test_ui_texture_gallery.cpp test_ui_particle_browser.cpp
            test_ui_name_guesses.cpp test_ui_mft_listview.cpp test_ui_setup_wizard.cpp test_ui_index_build.cpp
            test_ui_asset_age.cpp test_ui_submesh_names.cpp test_ui_star_view.cpp test_ui_list_sort.cpp test_ui_index_columns.cpp test_ui_select_debounce.cpp
            test_ui_sliced.cpp test_ui_quiet_wait.cpp test_ui_background_open.cpp test_ui_archive_again.cpp
            test_ui_shell.cpp test_ui_shell_windows.cpp test_ui_shell_dialogs.cpp test_ui_thin_scroll.cpp
            test_ui_shell_dress.cpp test_ui_shell_tools.cpp test_ui_export_jobs.cpp test_ui_atlas_export.cpp test_ui_window_faults.cpp test_ui_frame_pacer.cpp test_ui_any_alphabet.cpp test_ui_device_lost.cpp test_ui_shell_armor.cpp test_ui_shell_map_particles.cpp test_ui_shell_anim.cpp test_ui_shell_audio.cpp
            test_ui_shell_anim_docs.cpp test_ui_shell_move.cpp test_ui_shell_anim_skill.cpp test_ui_shell_sound_fields.cpp test_ui_shell_emote_play.cpp test_ui_shell_emote_play_dat.cpp
            test_ui_shell_bone_play.cpp test_ui_shell_bone_play_dat.cpp test_ui_shell_blend_dat.cpp test_ui_model_info_dat.cpp test_ui_surfaces_dat.cpp
            test_ui_shell_tables.cpp
            test_ui_shell_map_names.cpp test_ui_shell_map_pictures.cpp test_ui_shell_world_map.cpp test_ui_shell_map_piece.cpp
            test_ui_shell_portal.cpp test_ui_shell_content_tree.cpp
            test_ui_shell_content.cpp test_ui_shell_content_dat.cpp
            test_ui_shell_model_parts.cpp test_ui_shell_gadget.cpp test_ui_shell_variants.cpp test_ui_shell_fact_filter.cpp test_ui_model_sounds.cpp test_ui_sound_programs.cpp test_ui_character_sounds.cpp
            test_ui_shell_cinematic.cpp test_ui_cinematic_player.cpp test_ui_shell_composite.cpp test_ui_shell_material.cpp test_ui_shell_material_list.cpp
            test_ui_shell_model_collision.cpp test_ui_shell_portrait.cpp
            test_ui_riders.cpp
            test_ui_shell_popups.cpp test_ui_shell_cli.cpp
            test_ui_shell_image.cpp test_ui_shell_text.cpp test_ui_shell_text_search.cpp test_ui_shell_text_dat.cpp test_ui_shell_composite_dat.cpp
            test_ui_shell_textpack.cpp test_ui_shell_textpack_dat.cpp
            test_ui_shell_npc.cpp test_ui_shell_npc_dat.cpp test_ui_shell_spoken.cpp test_ui_shell_spoken_dat.cpp
            test_ui_shell_map_props.cpp test_ui_shell_map_markers.cpp test_ui_shell_map_states.cpp test_ui_shell_map_tools.cpp test_ui_map_changes.cpp test_ui_map_paths.cpp test_ui_map_live.cpp test_ui_map_body.cpp test_ui_map_flight.cpp test_ui_compare_pair.cpp test_ui_shell_similar.cpp
            test_ui_struct_tree.cpp test_ui_shell_photo.cpp test_ui_shell_print.cpp test_ui_shell_simple_obj.cpp test_ui_shell_pose.cpp test_ui_shell_emblem.cpp
            test_ui_shell_web.cpp test_ui_shell_whats_new.cpp test_ui_shell_new_version.cpp test_ui_shell_manifests.cpp test_ui_shell_music.cpp test_ui_shell_unused.cpp test_ui_shell_prop_finder.cpp test_ui_shell_exe_shaders.cpp test_ui_shell_chat_links.cpp test_ui_shell_collectibles.cpp test_ui_shell_mounts.cpp test_ui_shell_achievements.cpp test_ui_shell_collectibles_dat.cpp test_ui_shell_mounts_dat.cpp test_ui_shell_paged.cpp test_ui_shell_font.cpp test_ui_shell_font_dat.cpp test_ui_shell_books.cpp test_ui_shell_talks.cpp test_ui_book_pages.cpp test_ui_shell_tooltip.cpp test_ui_shell_picture_side.cpp
            test_ui_shell_gem_store.cpp test_ui_shell_compare.cpp
            test_ui_one_page.cpp test_ui_one_page_dat.cpp test_ui_shell_one_page.cpp
            test_ui_shell_museum.cpp
            test_ui_shell_picture_search.cpp
            test_ui_shell_builds.cpp
            test_ui_shell_skills.cpp
            test_ui_shell_emotes.cpp test_ui_shell_emotes_dat.cpp
            test_ui_creature_page.cpp test_ui_bar_page.cpp
            test_ui_shell_transformations.cpp test_ui_shell_transformations_dat.cpp
            test_ui_list_pictures_dat.cpp
            test_ui_shell_recipes.cpp
            test_ui_shell_stories.cpp
            test_ui_shell_favorites.cpp test_ui_favorite_things.cpp
            test_ui_wiki_pages.cpp
            test_ui_video_subtitles.cpp
            ${_cm_ui_bgfx_tests}
    DEPS    castlemist::ui ext::sqlite
    PRIVATE_HEADERS "${PROJECT_SOURCE_DIR}/src/ui")
# shell_app needs a process of its own: it starts sounds, and other groups turn the sound device
# off (CASTLEMIST_SILENT), which counts until the process ends.
castlemist_split_ctest(ui
    app shell_app
    photo shell_photo,shell_print
    timing frame_pacer,music_tool,select_debounce,ui_exe_shaders
    windows shell_transformations,shell_gem_store,shell_recipes,shell_collectibles,shell_achievements,ui_chat_links,ui_shell_spoken,shell_windows,shell_one_page,ui_unused,ui_picture_search,shell_stories,shell_mounts,ui_whats_new,shell_museum,shell_builds)
# test_ui_shell_dialogs.cpp reads the names of the shell's dialog elements off their source.
# test_ui_shell_tools: the classic dialogs' sources, ui/tools.slint and the tests/data/character account.
# test_ui_shell_popups: the popups' control maps against src/shell/ui/*.slint and the classic sources.
target_compile_definitions(cm_test_ui PRIVATE
    CM_SHELL_UI_DIR="${PROJECT_SOURCE_DIR}/src/shell/ui"
    CM_TEST_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/data"
    CM_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
# test_ui_shell_cli starts gw2dat_cli through the shell's runner: the program beside the test.
if (CASTLEMIST_BUILD_TOOLS)
    add_dependencies(cm_test_ui gw2dat_cli)
    target_compile_definitions(cm_test_ui PRIVATE CM_HAVE_CLI_TOOLS=1)
endif()

# The shell's material and cinematic cards, a gadget's States, a model's Variants, the new-version line and its Settings card, the short tour, the menus with the hotbar and the start page, and the Wiki button drawn headless by
# Slint's software renderer: a small window (tests/shell_ui) around each one's .slint file, so it builds
# without the shell itself.
if (CASTLEMIST_SHELL_BUILT)
    castlemist_add_test(shell_ui SOURCES test_shell_ui_amat.cpp test_shell_ui_cinematic.cpp test_shell_ui_new_version.cpp test_shell_ui_gadget.cpp test_shell_ui_variants.cpp test_shell_ui_wiki.cpp test_shell_ui_keys.cpp test_shell_ui_small_room.cpp test_shell_ui_scale.cpp
                        test_shell_ui_first_tour.cpp "${PROJECT_SOURCE_DIR}/src/ui/shell_first_tour.cpp"
                        test_shell_ui_windows.cpp "${PROJECT_SOURCE_DIR}/src/ui/hotbar.cpp" DEPS Slint::Slint
                        PRIVATE_HEADERS "${PROJECT_SOURCE_DIR}/include")
    slint_target_sources(cm_test_shell_ui shell_ui/amat_card.slint EDITION 1.19)
    slint_target_sources(cm_test_shell_ui shell_ui/cine_card.slint NAMESPACE cine_card EDITION 1.19)
    slint_target_sources(cm_test_shell_ui shell_ui/new_version_card.slint NAMESPACE cmnewversion EDITION 1.19)
    slint_target_sources(cm_test_shell_ui shell_ui/gadget_card.slint NAMESPACE cmgadget EDITION 1.19)
    slint_target_sources(cm_test_shell_ui shell_ui/variants_card.slint NAMESPACE cmvariants EDITION 1.19)
    slint_target_sources(cm_test_shell_ui shell_ui/first_tour_card.slint NAMESPACE cmfirsttour EDITION 1.19)
    slint_target_sources(cm_test_shell_ui shell_ui/wiki_card.slint NAMESPACE cmwiki EDITION 1.19)
    slint_target_sources(cm_test_shell_ui shell_ui/keys_card.slint NAMESPACE cmkeys EDITION 1.19)
    slint_target_sources(cm_test_shell_ui shell_ui/windows_card.slint NAMESPACE cmwindows EDITION 1.19)
    slint_target_sources(cm_test_shell_ui shell_ui/small_room_card.slint NAMESPACE cmroom EDITION 1.19)
    slint_target_sources(cm_test_shell_ui shell_ui/scale_card.slint NAMESPACE cmscale EDITION 1.19)
    castlemist_slint_runtime(cm_test_shell_ui)
    if (MINGW AND NOT CASTLEMIST_SLINT_DEBUG_INFO)   # as for the shell's own generated file
        get_target_property(_cm_slint_sources cm_test_shell_ui SOURCES)
        list(FILTER _cm_slint_sources INCLUDE REGEX "(^|/)slint_generated_[^/]+[.]cpp$")
        set_property(SOURCE ${_cm_slint_sources} APPEND PROPERTY COMPILE_OPTIONS
            "$<$<CONFIG:Debug>:-O1;-g0>" "$<$<CONFIG:Release>:-Os>")
    endif()
else()
    castlemist_gate_omit("cm_test_shell_ui (the short tour, and the material, cinematic and new-version cards drawn headless)" "the browser shell is not built")
endif()

if (NOT CASTLEMIST_BUILD_TOOLS)
    castlemist_gate_omit("gw2dat_cli tests (skillfx_cli_*, cli_*, gw2dat_ids, gw2index_path, blender_world_to_fbx, blender_world_fbx_*)"
        "CASTLEMIST_BUILD_TOOLS is OFF")
endif()

# Every entry with a success pattern must also check its exit code: CTest's
# PASS_REGULAR_EXPRESSION ignores it, so register such entries with
# castlemist_add_checked_test (tests/expect_exit.cmake).
get_property(_cm_checked GLOBAL PROPERTY CASTLEMIST_CHECKED_TESTS)
get_property(_cm_dir_tests DIRECTORY PROPERTY TESTS)
foreach(_cm_t IN LISTS _cm_dir_tests)
    get_test_property(${_cm_t} PASS_REGULAR_EXPRESSION _cm_re)
    if (_cm_re AND NOT _cm_t IN_LIST _cm_checked)
        message(FATAL_ERROR "test ${_cm_t} sets PASS_REGULAR_EXPRESSION but its exit code is not checked: "
                            "register it with castlemist_add_checked_test")
    endif()
endforeach()

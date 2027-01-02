include(FetchContent)
FetchContent_Declare(doctest
    GIT_REPOSITORY https://github.com/doctest/doctest.git
    GIT_TAG v2.4.11
    GIT_SHALLOW TRUE
    SYSTEM)
set(DOCTEST_NO_INSTALL ON CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(doctest)

add_executable(openbl_tests
    main.cpp
    test_ain.cpp
    test_andrei.cpp
    test_water.cpp
    test_andrei_blood.cpp
    test_gargoyle.cpp
    test_dogs.cpp
    test_hengeyokai.cpp
    test_jobs.cpp
    test_load_progress.cpp
    test_animation.cpp
    test_bik.cpp
    test_bone_chains.cpp
    test_bsp.cpp
    test_lightmap_ring.cpp
    test_camera_shot.cpp
    test_camera_track.cpp
    test_cameras.cpp
    test_character.cpp
    test_damage.cpp
    test_cloth.cpp
    test_conversation_body.cpp
    test_dialogue.cpp
    test_npc_bodies.cpp
    test_observatory.cpp
    test_patrols.cpp
    test_props.cpp
    test_glass.cpp
    test_glass_fracture.cpp
    test_glass_sounds.cpp
    test_bach.cpp
    test_blasts.cpp
    test_chang.cpp
    test_cheats.cpp
    test_scripted.cpp
    test_eye_gaze.cpp
    test_discipline_targets.cpp
    test_dlg.cpp
    test_feeding.cpp
    test_expressions.cpp
    test_face.cpp
    test_fnt.cpp
    test_particle.cpp
    test_particle_system.cpp
    test_path.cpp
    test_phy.cpp
    test_loose_things.cpp
    test_furniture_cover.cpp
    test_physics.cpp
    test_projection.cpp
    test_render_fx.cpp
    test_pickle.cpp
    test_player_view.cpp
    test_god_light.cpp
    test_rope.cpp
    test_runners.cpp
    test_tzimisce.cpp
    test_sav.cpp
    test_session.cpp
    test_shaft_lights.cpp
    test_fire_lights.cpp
    test_fire_air.cpp
    test_prop_lighting.cpp
    test_lamp_streaks.cpp
    test_water_sight.cpp
    # Those of the renderer that need no device.
    ${PROJECT_SOURCE_DIR}/src/render/baked_props.cpp
    ${PROJECT_SOURCE_DIR}/src/render/fire_lights.cpp
    ${PROJECT_SOURCE_DIR}/src/render/fire_sparks.cpp
    ${PROJECT_SOURCE_DIR}/src/render/lamp_streaks.cpp
    ${PROJECT_SOURCE_DIR}/src/render/light_styles.cpp
    ${PROJECT_SOURCE_DIR}/src/render/prop_lighting.cpp
    ${PROJECT_SOURCE_DIR}/src/render/openness.cpp
    ${PROJECT_SOURCE_DIR}/src/render/surface_grain.cpp
    ${PROJECT_SOURCE_DIR}/src/render/water_sight.cpp
    test_rain_cover.cpp
    test_lasting_blood.cpp
    test_celerity.cpp
    test_dust_motes.cpp
    test_eye_glint.cpp
    test_hair_parts.cpp
    test_face_shadow.cpp
    test_sky_repair.cpp
    test_glow.cpp
    test_lamp_shadows.cpp
    test_light_walls.cpp
    test_thin_things.cpp
    test_openness.cpp
    test_surface_grain.cpp
    test_room_box.cpp
    test_flash_shadow.cpp
    test_self_shadow.cpp
    test_body_shade.cpp
    test_kindred_skin.cpp
    test_model_lighting.cpp
    test_signs.cpp
    test_squads.cpp
    test_script.cpp
    test_script_files.cpp
    test_player_commands.cpp
    test_sim.cpp
    test_chase.cpp
    test_sound.cpp
    test_dsp.cpp
    test_room_audio.cpp
    test_sound_ways.cpp
    test_storm_sounds.cpp
    test_wind.cpp
    test_wet_footsteps.cpp
    test_vpk.cpp
    test_rats.cpp
    test_followers.cpp
    test_npc_voices.cpp
    test_npc_fires.cpp
    test_npc_comfort.cpp
    test_copy_props.cpp
    test_console.cpp
    test_zombies.cpp
    test_ghoul_crouchers.cpp
    test_ming_xiao.cpp
    test_game_filesystem.cpp
    test_kv_patch.cpp
    test_map_build.cpp
    test_map_edit.cpp
    test_map_patches.cpp
    test_nav_build.cpp
    test_mod_settings.cpp
    test_mod_events.cpp
    test_mod_interface.cpp
    test_travel_maps.cpp
    test_mods.cpp
    test_image_decode.cpp
    test_image_io.cpp
    test_keyvalues.cpp
    test_lip.cpp
    test_mdl.cpp
    test_modding.cpp
    test_anim_events.cpp
    test_shells.cpp
    test_flamethrower.cpp
    test_melee.cpp
    test_places.cpp
    test_inspection.cpp
    test_light_dynamic.cpp
    test_logic_visibility.cpp
    test_map_classes.cpp
    test_perception.cpp
    test_ranged.cpp
    test_reactions.cpp
    test_areas.cpp
    test_cops.cpp
    test_frenzy.cpp
    test_staking.cpp
    test_npc_powers.cpp
    test_presence.cpp
    test_fortitude.cpp
    test_wall_cover.cpp
    test_melee_aim.cpp
    test_melee_weight.cpp
    test_potence.cpp
    test_music.cpp
    test_small_sounds.cpp
    test_hunted.cpp
    test_stealth_kill.cpp
    test_terminal.cpp
    test_stacking.cpp
    test_item_grid.cpp
    test_text_data.cpp
    test_tth.cpp
    test_vcd.cpp
    test_vdata.cpp
    test_vmt.cpp
    test_vmt_proxies.cpp
    test_vtf.cpp
    test_wav.cpp)
target_link_libraries(openbl_tests PRIVATE openbl::core openbl::formats openbl::vfs openbl::anim openbl::particles openbl::sim openbl::script openbl::game openbl::modding doctest::doctest ZLIB::ZLIB openbl_options openbl_glm)
# The tests' own code is compiled without optimisation, what they test with
# it: they are three fifths of a full build's compiling, and take a third of
# the time so (docs/ARCHITECTURE.md, decision 10). For this folder alone.
if(MSVC)
    foreach(config RELWITHDEBINFO RELEASE)
        string(REPLACE "/O2" "/Od" CMAKE_CXX_FLAGS_${config} "${CMAKE_CXX_FLAGS_${config}}")
        string(REPLACE "/Ob2" "/Ob0" CMAKE_CXX_FLAGS_${config} "${CMAKE_CXX_FLAGS_${config}}")
    endforeach()
endif()
# The renderer's headers alone (render/projection.hpp): the tests draw nothing.
target_include_directories(openbl_tests PRIVATE ${PROJECT_SOURCE_DIR}/src/render/include)
# Header-only render pieces (dynamic_light.hpp) without linking the renderer.
target_include_directories(openbl_tests PRIVATE ${PROJECT_SOURCE_DIR}/src/render/include)
# The same for the interface (ui/menu_fade.hpp).
target_include_directories(openbl_tests PRIVATE ${PROJECT_SOURCE_DIR}/src/ui/include)
# Include real std headers instead of doctest's forward declarations, which newer MSVC rejects.
target_compile_definitions(openbl_tests PRIVATE DOCTEST_CONFIG_USE_STD_HEADERS
    OPENBL_EXAMPLES_DIR="${PROJECT_SOURCE_DIR}/docs/examples")
if(OPENBL_WITH_FFMPEG)
    target_link_libraries(openbl_tests PRIVATE openbl::media)
    target_compile_definitions(openbl_tests PRIVATE OPENBL_WITH_FFMPEG)
    openbl_copy_ffmpeg_dlls(openbl_tests)
endif()

# Tests that need real game data read OPENBL_GAME_DIR and are skipped when it is unset.
add_test(NAME openbl_tests COMMAND openbl_tests)

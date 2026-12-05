add_library(openbl_game
    barter.cpp
    boss_bars.cpp
    damage_floaters.cpp
    camera.cpp
    conversation_body.cpp
    dialogue.cpp
    eye_gaze.cpp
    face.cpp
    feed_animation.cpp
    stealth_kill.cpp
    map_fixes.cpp
    melee.cpp
    nav.cpp
    ragdoll.cpp
    hitboxes.cpp
    npc_actions.cpp
    npc_bodies.cpp
    npc_patrols.cpp
    npc_places.cpp
    followers.cpp
    chang_brothers.cpp
    npc_walk.cpp
    choreo_scenes.cpp
    scripted_sequences.cpp
    discipline_victims.cpp
    npc_brawl.cpp
    npc_combat.cpp
    npc_cover.cpp
    npc_reactions.cpp
    options.cpp
    player_body.cpp
    player_view.cpp
    wizard.cpp
    saves.cpp
    screen_shake.cpp
    session.cpp
    sound_player.cpp
    terminal.cpp
    terminal_display.cpp
    travel.cpp
    rats.cpp
    werewolf.cpp
    zombies.cpp)
add_library(openbl::game ALIAS openbl_game)

target_include_directories(openbl_game PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(openbl_game PUBLIC openbl::anim openbl::audio openbl::script openbl::sim openbl::vfs PRIVATE openbl_options)

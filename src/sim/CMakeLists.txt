add_library(openbl_sim
    advancement.cpp
    camera_track.cpp
    interesting_place.cpp
    character.cpp
    classes.cpp
    collision.cpp
    beam.cpp
    cover_hint.cpp
    creation.cpp
    damage.cpp
    discipline_targets.cpp
    disciplines.cpp
    effects.cpp
    entity.cpp
    env_particle.cpp
    feeding.cpp
    filters.cpp
    logic.cpp
    movers.cpp
    npc.cpp
    npc_camera.cpp
    patrol.cpp
    perception.cpp
    physics.cpp
    player.cpp
    props.cpp
    ranged.cpp
    reactions.cpp
    scene.cpp
    scripted.cpp
    security_camera.cpp
    signs.cpp
    squads.cpp
    sound.cpp
    stealth_kill.cpp
    triggers.cpp
    usables.cpp
    cops.cpp
    frenzy.cpp
    world.cpp
    werewolf.cpp
    zombie.cpp
    follower.cpp)
add_library(openbl::sim ALIAS openbl_sim)

target_include_directories(openbl_sim PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(openbl_sim PUBLIC openbl::formats PRIVATE openbl::vfs openbl_options)

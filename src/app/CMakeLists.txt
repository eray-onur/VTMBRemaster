# The game itself.
add_executable(VTMBRemastered main.cpp camera.cpp drive.cpp render_thread.cpp)
target_link_libraries(VTMBRemastered PRIVATE openbl::core openbl::render openbl::sim openbl::script openbl::game openbl::ui openbl::audio openbl::vfs openbl::platform openbl_glm openbl_options)
if(MSVC)
    # main.cpp holds more sections than an object file takes by default.
    target_compile_options(VTMBRemastered PRIVATE /bigobj)
endif()

openbl_add_shader(VTMBRemastered ${PROJECT_SOURCE_DIR}/shaders/textured.hlsl vert vs_main openbl_textured_vs)
openbl_add_shader(VTMBRemastered ${PROJECT_SOURCE_DIR}/shaders/textured.hlsl frag ps_main openbl_textured_ps)

if(WIN32)
    # A console program, so that a terminal shows its output and waits for it;
    # started from the desktop it has no console window (app.manifest,
    # platform::log_without_terminal). SDL3 does not need SDL_main with a
    # plain main().
    target_sources(VTMBRemastered PRIVATE app.manifest)
    set_target_properties(VTMBRemastered PROPERTIES WIN32_EXECUTABLE OFF)
endif()

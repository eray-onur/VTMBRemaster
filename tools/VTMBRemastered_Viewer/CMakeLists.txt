add_executable(VTMBRemastered_Viewer main.cpp camera.cpp drive.cpp render_thread.cpp)
target_link_libraries(VTMBRemastered_Viewer PRIVATE openbl::render openbl::sim openbl::script openbl::game openbl::ui openbl::audio openbl::vfs openbl::platform openbl_glm openbl_options)
if(MSVC)
    # main.cpp holds more sections than an object file takes by default.
    target_compile_options(VTMBRemastered_Viewer PRIVATE /bigobj)
endif()

openbl_add_shader(VTMBRemastered_Viewer ${PROJECT_SOURCE_DIR}/shaders/textured.hlsl vert vs_main openbl_textured_vs)
openbl_add_shader(VTMBRemastered_Viewer ${PROJECT_SOURCE_DIR}/shaders/textured.hlsl frag ps_main openbl_textured_ps)

if(WIN32)
    # Keep a console for log output; SDL3 does not need SDL_main with a plain main().
    set_target_properties(VTMBRemastered_Viewer PROPERTIES WIN32_EXECUTABLE OFF)
endif()

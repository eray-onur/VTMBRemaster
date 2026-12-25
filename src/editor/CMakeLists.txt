# The mod editor (docs/MOD_EDITOR.md): a program of its own beside the game's,
# which it starts to play a mod.
add_library(openbl_imgui STATIC
    ${imgui_SOURCE_DIR}/imgui.cpp
    ${imgui_SOURCE_DIR}/imgui_draw.cpp
    ${imgui_SOURCE_DIR}/imgui_tables.cpp
    ${imgui_SOURCE_DIR}/imgui_widgets.cpp
    ${imgui_SOURCE_DIR}/misc/cpp/imgui_stdlib.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_sdl3.cpp)
target_include_directories(openbl_imgui SYSTEM PUBLIC ${imgui_SOURCE_DIR} ${imgui_SOURCE_DIR}/backends ${imgui_SOURCE_DIR}/misc/cpp)
target_compile_definitions(openbl_imgui PUBLIC IMGUI_DISABLE_OBSOLETE_FUNCTIONS)
target_link_libraries(openbl_imgui PRIVATE SDL3::SDL3-static)

add_executable(VTMBModEditor main.cpp
    dialogue_view.cpp voice_player.cpp new_things.cpp editor.cpp imgui_renderer.cpp input_script.cpp map_view.cpp preview.cpp table_view.cpp)
target_link_libraries(VTMBModEditor PRIVATE openbl_imgui openbl::modding openbl::audio openbl::game openbl::render openbl::formats openbl::vfs openbl::rhi openbl::platform SDL3::SDL3-static openbl_glm openbl_options)
openbl_add_shader(VTMBModEditor ${PROJECT_SOURCE_DIR}/shaders/imgui.hlsl vert vs_main openbl_imgui_vs)
openbl_add_shader(VTMBModEditor ${PROJECT_SOURCE_DIR}/shaders/imgui.hlsl frag ps_main openbl_imgui_ps)
# Beside the game's program, which it starts.
set_target_properties(VTMBModEditor PROPERTIES RUNTIME_OUTPUT_DIRECTORY $<TARGET_FILE_DIR:VTMBRemastered>)
if(WIN32)
    target_sources(VTMBModEditor PRIVATE ${PROJECT_SOURCE_DIR}/src/app/app.manifest)
    set_target_properties(VTMBModEditor PROPERTIES WIN32_EXECUTABLE OFF)
endif()

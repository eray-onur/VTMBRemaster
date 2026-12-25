# What making mods needs beyond playing them: checking one, and turning its
# whole files into patches. For openbl-cli and the mod editor.
add_library(openbl_modding
    dialogue.cpp
    map_edit.cpp
    mod_check.cpp
    mod_patches.cpp
    project.cpp
    templates.cpp)
add_library(openbl::modding ALIAS openbl_modding)

target_include_directories(openbl_modding PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(openbl_modding PUBLIC openbl::formats openbl::vfs PRIVATE openbl::sim openbl::script openbl::game openbl_options)

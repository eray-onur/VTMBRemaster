add_library(openbl_ui
    character_sheet.cpp
    confirm_dialog.cpp
    credits.cpp
    console_dialog.cpp
    hotkeys_window.cpp
    main_menu.cpp
    load_dialog.cpp
    mods_dialog.cpp
    wizard_screen.cpp
    options_dialog.cpp
    inventory.cpp
    dialogue_box.cpp
    hud.cpp
    sign.cpp
    hud_text.cpp
    info_window.cpp
    mod_elements.cpp
    travel_map.cpp
    loading_screen.cpp
    terminal_screen.cpp)
add_library(openbl::ui ALIAS openbl_ui)

target_include_directories(openbl_ui PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(openbl_ui PUBLIC openbl::render openbl::sim openbl::game PRIVATE openbl_options)

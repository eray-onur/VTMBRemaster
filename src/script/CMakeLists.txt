add_library(openbl_script
    python_files.cpp
    python_host.cpp)
add_library(openbl::script ALIAS openbl_script)

target_include_directories(openbl_script PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(openbl_script PUBLIC openbl::sim openbl::vfs PRIVATE openbl_python21 openbl_options)

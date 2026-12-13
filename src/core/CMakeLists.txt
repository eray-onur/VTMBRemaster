add_library(openbl_core
    jobs.cpp)
add_library(openbl::core ALIAS openbl_core)

target_include_directories(openbl_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(openbl_core PRIVATE openbl_options)

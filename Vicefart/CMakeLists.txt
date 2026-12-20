cmake_minimum_required(VERSION 3.20)
project(Vicefart VERSION 0.5.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_library(Vicefart SHARED
    src/config.cpp
    src/data_catalog.cpp
    src/features.cpp
    src/game_helpers.cpp
    src/jobs.cpp
    src/visuals.cpp
    src/vehicle_extras.cpp
    src/world_life.cpp
    src/sandbox_and_builds.cpp
    src/story_stats.cpp
    src/world_hooks.cpp
    src/restricted_port.cpp
    src/wardrobe_and_body.cpp
    src/drivetrain_lite.cpp
    src/preview_cache.cpp
    src/menu_builder.cpp
    src/ui_renderer.cpp
    src/dllmain.cpp
)

target_include_directories(Vicefart PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/sdk/inc
)

target_link_libraries(Vicefart PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/sdk/lib/ViceHook.lib
    user32
)

target_compile_definitions(Vicefart PRIVATE
    WIN32_LEAN_AND_MEAN
    NOMINMAX
    _CRT_SECURE_NO_WARNINGS
)

if (MSVC)
    target_compile_options(Vicefart PRIVATE /W3 /O2 /EHsc /utf-8 /MT)
endif()

set_target_properties(Vicefart PROPERTIES
    PREFIX ""
    SUFFIX ".asi"
    OUTPUT_NAME "Vicefart"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
)

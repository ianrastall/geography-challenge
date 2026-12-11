cmake_minimum_required(VERSION 3.22)
project(GeographyChallenge LANGUAGES CXX)

if(NOT WIN32)
    message(FATAL_ERROR "The native desktop app currently uses the Windows SDK.")
endif()
find_package(Python3 REQUIRED COMPONENTS Interpreter)

set(APP_DIR "${CMAKE_BINARY_DIR}/app")
set(ASSET_DIR "${APP_DIR}/assets")
file(GLOB FACTBOOKS CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/*-factbook.md")
file(GLOB FLAGS CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/assets/flags/*.png")
file(GLOB DIVISION_MAPS CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/map_data/divisions/*.topo.json")
file(GLOB_RECURSE LEARN_CARDS CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/map_data/learn_cards/*.md")
file(GLOB DIVISION_BLURBS CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/map_data/division-blurbs.json")
set(DIVISION_INPUTS "${CMAKE_CURRENT_BINARY_DIR}/division-inputs.txt")
file(GENERATE OUTPUT "${DIVISION_INPUTS}" CONTENT "${DIVISION_MAPS}\n${DIVISION_BLURBS}\n${LEARN_CARDS}\n")
add_custom_command(
    OUTPUT "${ASSET_DIR}/atlas.bin"
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/pack_desktop_atlas.py" "${ASSET_DIR}/atlas.bin"
    DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tools/pack_desktop_atlas.py"
        "${CMAKE_CURRENT_SOURCE_DIR}/map_data/world.topo.json"
        "${CMAKE_CURRENT_SOURCE_DIR}/map_data/europe.topo.json"
        "${CMAKE_CURRENT_SOURCE_DIR}/map_data/factbook-cards.json"
        "${CMAKE_CURRENT_SOURCE_DIR}/map_data/division-capitals.json"
        "${DIVISION_INPUTS}" ${DIVISION_MAPS} ${DIVISION_BLURBS} ${FACTBOOKS} ${LEARN_CARDS}
    VERBATIM
)
add_custom_command(
    OUTPUT "${ASSET_DIR}/flags.stamp"
    COMMAND "${CMAKE_COMMAND}" -E copy_directory "${CMAKE_CURRENT_SOURCE_DIR}/assets/flags" "${ASSET_DIR}/flags"
    COMMAND "${CMAKE_COMMAND}" -E touch "${ASSET_DIR}/flags.stamp"
    DEPENDS ${FLAGS}
    VERBATIM
)
add_custom_target(atlas_assets DEPENDS "${ASSET_DIR}/atlas.bin" "${ASSET_DIR}/flags.stamp")

add_executable(GeographyChallenge WIN32 desktop/main.cpp desktop/atlas.cpp desktop/quiz.cpp)
add_dependencies(GeographyChallenge atlas_assets)
target_compile_features(GeographyChallenge PRIVATE cxx_std_20)
target_compile_definitions(GeographyChallenge PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
target_link_libraries(GeographyChallenge PRIVATE gdiplus comctl32 shell32)
if(MSVC)
    target_compile_options(GeographyChallenge PRIVATE /utf-8 /W4)
else()
    target_compile_options(GeographyChallenge PRIVATE -Wall -Wextra -Wpedantic)
    target_link_options(GeographyChallenge PRIVATE -municode -static)
endif()
set_target_properties(GeographyChallenge PROPERTIES RUNTIME_OUTPUT_DIRECTORY "$<1:${APP_DIR}>")

enable_testing()
add_test(NAME desktop_smoke COMMAND GeographyChallenge --self-test)

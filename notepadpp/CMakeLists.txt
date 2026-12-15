cmake_minimum_required(VERSION 3.24)
set(OPTIEDITOR_RELEASE_VERSION "0.1.0" CACHE STRING "OptiEditor plugin build version")
project(OptiEditorNotepadPlusPlus VERSION ${OPTIEDITOR_RELEASE_VERSION} LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(Python3 REQUIRED COMPONENTS Interpreter)
set(SCHEMA_INPUT "${CMAKE_CURRENT_SOURCE_DIR}/../schema/optiscaler-v10-master.json")
set(SCHEMA_GENERATED_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated")
set(SCHEMA_GENERATED_CPP "${SCHEMA_GENERATED_DIR}/OptiScalerV10Schema.cpp")
add_custom_command(
    OUTPUT "${SCHEMA_GENERATED_CPP}"
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/generate_v10_schema.py"
            --input "${SCHEMA_INPUT}" --output "${SCHEMA_GENERATED_CPP}"
    DEPENDS "${SCHEMA_INPUT}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/generate_v10_schema.py"
    VERBATIM
)

add_library(OptiEditorCore STATIC
    src/IniBuffer.cpp
    src/Favorites.cpp
    src/PanelLayout.cpp
    src/Schema.cpp
    "${SCHEMA_GENERATED_CPP}"
)
target_include_directories(OptiEditorCore PUBLIC include PRIVATE "${SCHEMA_GENERATED_DIR}")
target_compile_definitions(OptiEditorCore PRIVATE UNICODE _UNICODE)

add_executable(OptiEditorNativeTests tests/native_tests.cpp)
target_link_libraries(OptiEditorNativeTests PRIVATE OptiEditorCore)
enable_testing()
add_test(NAME OptiEditorNativeTests COMMAND OptiEditorNativeTests)

if(WIN32)
    enable_language(RC)
    add_library(OptiEditor SHARED
        src/Plugin.cpp
        src/Panel.cpp
        src/OptiEditor.rc
    )
    target_include_directories(OptiEditor PRIVATE include vendor/notepadpp "${SCHEMA_GENERATED_DIR}")
    target_compile_definitions(OptiEditor PRIVATE UNICODE _UNICODE NOMINMAX _WIN32_WINNT=0x0A00 OPTIEDITOR_NPP_VERSION="${PROJECT_VERSION}")
    target_link_libraries(OptiEditor PRIVATE OptiEditorCore comctl32 user32 gdi32 shell32)
    if(MINGW)
        target_link_options(OptiEditor PRIVATE -static -static-libgcc -static-libstdc++)
    endif()
    set_target_properties(OptiEditor PROPERTIES
        PREFIX ""
        OUTPUT_NAME "OptiEditor"
        RUNTIME_OUTPUT_DIRECTORY "$<1:${CMAKE_CURRENT_BINARY_DIR}/stage/OptiEditor>"
        LIBRARY_OUTPUT_DIRECTORY "$<1:${CMAKE_CURRENT_BINARY_DIR}/stage/OptiEditor>"
    )
    if(MSVC)
        target_compile_options(OptiEditor PRIVATE /W4 /utf-8 /permissive-)
        target_compile_options(OptiEditorCore PRIVATE /W4 /utf-8 /permissive-)
        target_compile_options(OptiEditorNativeTests PRIVATE /W4 /utf-8 /permissive-)
    else()
        target_compile_options(OptiEditor PRIVATE -Wall -Wextra -Wpedantic)
        target_compile_options(OptiEditorCore PRIVATE -Wall -Wextra -Wpedantic)
        target_compile_options(OptiEditorNativeTests PRIVATE -Wall -Wextra -Wpedantic)
    endif()
endif()

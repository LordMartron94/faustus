set(faustus_project_options)
if(TARGET MergeSource::Options)
    set(faustus_project_options MergeSource::Options)
endif()

include("${PROJECT_SOURCE_DIR}/libs/janus/cmake/JanusPactum.cmake")
janus_pactum_generate(faustus_bindings
    INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/faustus.pactum"
    NAME faustus
    MODULES
        "nexus=${PROJECT_SOURCE_DIR}/libs/nexus/nexus.pactum"
        "blaze=${PROJECT_SOURCE_DIR}/libs/blaze/blaze.pactum"
    BACKENDS
        "${PROJECT_SOURCE_DIR}/libs/nexus/nexus.janus"
        "${PROJECT_SOURCE_DIR}/libs/blaze/blaze.janus"
        "${CMAKE_CURRENT_SOURCE_DIR}/faustus.janus")

# Keep the single public source header as a generated, reviewable snapshot.
# It is deliberately not a BYPRODUCT: make clean must not delete tracked files.
add_custom_command(TARGET faustus_bindings POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${faustus_bindings_HEADER}" "${CMAKE_CURRENT_SOURCE_DIR}/faustus.h"
    VERBATIM)

file(GLOB_RECURSE faustus_sources CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.c")
add_library(faustus SHARED ${faustus_sources} "${faustus_bindings_ABI}")
add_library(Faustus::Faustus ALIAS faustus)
add_dependencies(faustus faustus_bindings)

target_include_directories(faustus PUBLIC
    "${faustus_bindings_OUTPUT_DIRECTORY}"
    "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(faustus
    PRIVATE ${faustus_project_options}
    PUBLIC Nexus::Nexus Echo::Echo Blaze::Blaze)

file(GLOB faustus_test_sources CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tests/*.c")
if(BUILD_TESTING AND faustus_test_sources)
    add_executable(faustus_tests ${faustus_test_sources})
    target_link_libraries(faustus_tests PRIVATE ${faustus_project_options} Faustus::Faustus)
    add_test(NAME faustus_tests COMMAND faustus_tests)
endif()

if(BUILD_TESTING)
    find_package(Python3 COMPONENTS Interpreter QUIET)
    if(Python3_Interpreter_FOUND)
        add_test(NAME faustus_python_bindings
            COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_bindings.py"
                "${faustus_bindings_PYTHON}" $<TARGET_FILE:faustus>)
    endif()
endif()

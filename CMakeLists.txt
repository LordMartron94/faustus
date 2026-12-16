file(GLOB_RECURSE faustus_sources CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/src/*.c"
)

add_library(faustus SHARED ${faustus_sources})
add_library(Faustus::Faustus ALIAS faustus)

target_include_directories(faustus PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}"
)

target_link_libraries(faustus
    PUBLIC Nexus::Nexus Echo::Echo Blaze::Blaze
)

file(GLOB faustus_test_sources CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/*.c"
)

if(BUILD_TESTING AND faustus_test_sources)
    add_executable(faustus_tests ${faustus_test_sources})

    target_link_libraries(faustus_tests PRIVATE Faustus::Faustus)

    add_test(NAME faustus_tests COMMAND faustus_tests)
endif()

if(BUILD_TESTING)
    find_package(Python3 3.12 COMPONENTS Interpreter QUIET)

    if(Python3_Interpreter_FOUND)
        add_test(NAME faustus_python_bindings
            COMMAND "${CMAKE_COMMAND}" -E env
                "PYTHONPATH=${CMAKE_CURRENT_SOURCE_DIR}/python/src"
                "FAUSTUS_LIBRARY=$<TARGET_FILE:faustus>"
                "${Python3_EXECUTABLE}" -m unittest discover
                -s "${CMAKE_CURRENT_SOURCE_DIR}/python/tests" -v
        )

        set_tests_properties(faustus_python_bindings PROPERTIES TIMEOUT 60)
    endif()
endif()

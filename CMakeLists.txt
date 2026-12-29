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

if(BUILD_TESTING)
    foreach(faustus_test projection ledger transfer period correction purchase waterfall schedule card check target subscription wealth debt closing report draft buffer suggestion runway statement order forecast)
        string(REPLACE "projection_" "" faustus_test_target "faustus_${faustus_test}_tests")
        add_executable(${faustus_test_target} "tests/f_${faustus_test}_tests.c")
        target_link_libraries(${faustus_test_target} PRIVATE Faustus::Faustus)
        add_test(NAME ${faustus_test_target} COMMAND ${faustus_test_target})
    endforeach()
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

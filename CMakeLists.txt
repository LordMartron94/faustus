file(GLOB_RECURSE faustus_sources CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/src/*.c"
)

if(faustus_sources)
    add_library(faustus SHARED ${faustus_sources})

    target_include_directories(faustus PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
    target_link_libraries(faustus
        PRIVATE MergeSource::Options
        PUBLIC Nexus::Nexus Echo::Echo Blaze::Blaze
    )
else()
    add_library(faustus INTERFACE)

    target_include_directories(faustus INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}")
    target_link_libraries(faustus
        INTERFACE Nexus::Nexus Echo::Echo Blaze::Blaze
    )
endif()

add_library(Faustus::Faustus ALIAS faustus)

option(FAUSTUS_BUILD_BENCHMARKS "Build the optional Python benchmark shim" OFF)

if(FAUSTUS_BUILD_BENCHMARKS)
    add_library(faustus_benchmark SHARED benchmarks/f_benchmark.c)

    target_link_libraries(faustus_benchmark PRIVATE MergeSource::Options Faustus::Faustus)
endif()

file(GLOB faustus_test_sources CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/*.c"
)

if(BUILD_TESTING AND faustus_test_sources)
    add_executable(faustus_tests ${faustus_test_sources})

    target_link_libraries(faustus_tests PRIVATE MergeSource::Options Faustus::Faustus)

    add_test(NAME faustus_tests COMMAND faustus_tests)
endif()

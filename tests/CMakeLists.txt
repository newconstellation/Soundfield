include(FetchContent)

FetchContent_Declare(googletest
    GIT_REPOSITORY https://github.com/google/googletest.git
    GIT_TAG        v1.15.2
    GIT_SHALLOW    TRUE)
set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(googletest)

add_executable(sf2dsp_tests
    AFormatTests.cpp
    EngineTests.cpp
    GeometryTests.cpp
    LiveModeTests.cpp
    QualityTests.cpp
    ShotgunTests.cpp
    LimiterTests.cpp
    DirectOutsTests.cpp
    OutputRoutingTests.cpp
)
target_link_libraries(sf2dsp_tests PRIVATE sf2dsp GTest::gtest_main)

if(TARGET sf2sofa)
    target_sources(sf2dsp_tests PRIVATE SofaTests.cpp)
    target_link_libraries(sf2dsp_tests PRIVATE sf2sofa)
    target_compile_definitions(sf2dsp_tests PRIVATE SF2_TEST_SOFA_FILE="${SF2_TEST_SOFA_FILE}")
endif()

include(GoogleTest)
gtest_discover_tests(sf2dsp_tests)

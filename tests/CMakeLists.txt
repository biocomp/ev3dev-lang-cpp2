add_executable(api_tests api_tests.cpp)

target_link_libraries(api_tests PRIVATE ev3dev project_options project_warnings Catch2::Catch2WithMain)

catch_discover_tests(api_tests TEST_PREFIX "api_tests.")

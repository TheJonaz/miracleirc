add_executable(mircale_tests
    testing.cpp
    test_casemap.cpp
    test_eventbus.cpp
    test_format.cpp
    test_isupport.cpp
    test_linkify.cpp
    test_malformed.cpp
    test_parser.cpp
    test_serialize.cpp
    test_session.cpp
    test_tags.cpp)

target_include_directories(mircale_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(mircale_tests PRIVATE mircale mircale_warnings)

add_test(NAME mircale_tests COMMAND mircale_tests)

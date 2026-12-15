add_executable(miracle_tests
    testing.cpp
    test_binary.cpp
    test_casemap.cpp
    test_eventbus.cpp
    test_format.cpp
    test_isupport.cpp
    test_linkify.cpp
    test_malformed.cpp
    test_parser.cpp
    test_serialize.cpp
    test_script.cpp
    test_session.cpp
    test_tags.cpp)

if(MIRACLE_FISH)
    target_sources(miracle_tests PRIVATE test_fish.cpp test_session_fish.cpp)
endif()

target_include_directories(miracle_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(miracle_tests PRIVATE miracle miracle_warnings)

add_test(NAME miracle_tests COMMAND miracle_tests)

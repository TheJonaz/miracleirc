# libmircale — the protocol core.
#
# This library must never gain a dependency on Qt or on any I/O facility.
# It is pure data in, pure data out, so that the whole of the IRC wire format
# can be exercised by unit tests without opening a socket. Everything that
# needs a socket or a widget lives in a layer above this one.

add_library(mircale
    src/casemap.cpp
    src/eventbus.cpp
    src/events.cpp
    src/format.cpp
    src/isupport.cpp
    src/linkify.cpp
    src/message.cpp
    src/network.cpp
    src/palette.cpp
    src/parser.cpp
    src/session.cpp
    src/tags.cpp)

add_library(Mircale::core ALIAS mircale)

target_include_directories(mircale PUBLIC include)
target_link_libraries(mircale PRIVATE mircale_warnings)

set_target_properties(mircale PROPERTIES
    VERSION ${PROJECT_VERSION}
    OUTPUT_NAME mircale)

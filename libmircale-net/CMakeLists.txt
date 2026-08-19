# libmircale-net — the transport.
#
# The only place in the project that owns a socket. Everything it knows about
# the protocol it borrows from libmircale; nothing here should need a test
# that a test in libmircale could not express more cheaply.

find_package(Qt6 REQUIRED COMPONENTS Core Network)

# The header is listed as a source on purpose: it carries Q_OBJECT, and
# AUTOMOC only finds headers that are either listed here or sit beside a
# source of the same base name. Ours lives under include/, so it must be
# named explicitly or moc never runs and the vtable goes missing at link time.
qt_add_library(mircale-net STATIC
    src/connection.cpp
    include/mircale/net/connection.h)

add_library(Mircale::net ALIAS mircale-net)

target_include_directories(mircale-net PUBLIC include)
target_link_libraries(mircale-net
    PUBLIC mircale Qt6::Core Qt6::Network
    PRIVATE mircale_qt_warnings)

set_target_properties(mircale-net PROPERTIES AUTOMOC ON)

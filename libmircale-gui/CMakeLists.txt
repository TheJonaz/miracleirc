# libmircale-gui — the interface.
#
# Headers carrying Q_OBJECT are listed as sources because they live under
# include/ rather than beside their .cpp, and AUTOMOC only finds headers that
# are either listed here or sit next to a source of the same base name.

find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets)

qt_add_library(mircale-gui STATIC
    src/chatview.cpp
    src/chatwindow.cpp
    src/inputbox.cpp
    src/mainwindow.cpp
    src/nicklistview.cpp
    src/theme.cpp
    include/mircale/gui/chatview.h
    include/mircale/gui/chatwindow.h
    include/mircale/gui/inputbox.h
    include/mircale/gui/mainwindow.h
    include/mircale/gui/nicklistview.h)

add_library(Mircale::gui ALIAS mircale-gui)

target_include_directories(mircale-gui PUBLIC include)
target_link_libraries(mircale-gui
    PUBLIC mircale mircale-net Qt6::Core Qt6::Gui Qt6::Widgets
    PRIVATE mircale_qt_warnings)

set_target_properties(mircale-gui PROPERTIES AUTOMOC ON)

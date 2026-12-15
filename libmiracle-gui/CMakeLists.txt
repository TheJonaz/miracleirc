# libmiracle-gui — the interface.
#
# Headers carrying Q_OBJECT are listed as sources because they live under
# include/ rather than beside their .cpp, and AUTOMOC only finds headers that
# are either listed here or sit next to a source of the same base name.

find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets Network)

qt_add_library(miracle-gui STATIC
    src/aboutdialog.cpp
    src/asciiplay.cpp
    src/banlistdialog.cpp
    src/channellistdialog.cpp
    src/autorule.cpp
    src/chatview.cpp
    src/chatwindow.cpp
    src/connectdialog.cpp
    src/dccmanager.cpp
    src/identd.cpp
    src/inputbox.cpp
    src/mainwindow.cpp
    src/mediauploader.cpp
    src/nicklistview.cpp
    src/noteswindow.cpp
    src/panelopacity.cpp
    src/screenshot.cpp
    src/scripteditor.cpp
    src/scripting.cpp
    src/serverlistdialog.cpp
    src/settingsdialog.cpp
    src/theme.cpp
    src/updatechecker.cpp
    include/miracle/gui/aboutdialog.h
    include/miracle/gui/asciiplay.h
    include/miracle/gui/banlistdialog.h
    include/miracle/gui/channellistdialog.h
    include/miracle/gui/autorule.h
    include/miracle/gui/chatview.h
    include/miracle/gui/chatwindow.h
    include/miracle/gui/connectdialog.h
    include/miracle/gui/dccmanager.h
    include/miracle/gui/inputbox.h
    include/miracle/gui/mainwindow.h
    include/miracle/gui/mediauploader.h
    include/miracle/gui/nicklistview.h
    include/miracle/gui/noteswindow.h
    include/miracle/gui/screenshot.h
    include/miracle/gui/scripteditor.h
    include/miracle/gui/serverlistdialog.h
    include/miracle/gui/settingsdialog.h
    include/miracle/gui/updatechecker.h)

add_library(Miracle::gui ALIAS miracle-gui)

target_include_directories(miracle-gui PUBLIC include)
target_link_libraries(miracle-gui
    PUBLIC miracle miracle-net Qt6::Core Qt6::Gui Qt6::Widgets Qt6::Network
    PRIVATE miracle_qt_warnings)

set_target_properties(miracle-gui PROPERTIES AUTOMOC ON)

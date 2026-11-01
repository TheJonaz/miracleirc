# MiracleIRC for phones — Android and iOS, in Qt Quick.
#
# Built on the same libmiracle and libmiracle-net as the desktop client; only
# the interface is its own. Builds on the desktop too (MIRACLE_BUILD_MOBILE),
# which is how the interface is tried out without a phone.

find_package(Qt6 6.8 REQUIRED COMPONENTS Core Gui Network Qml Quick QuickControls2)

qt_standard_project_setup(REQUIRES 6.8)

qt_add_executable(miracle-mobile
    src/main.cpp
    src/ircclient.cpp
    src/ircclient.h
    src/messagemodel.cpp
    src/messagemodel.h
    src/platform.cpp
    src/platform.h
    src/richtext.cpp
    src/richtext.h)

# The app icon, for the About box, under a short name of its own.
set(MIRACLE_MOBILE_ICON "${PROJECT_SOURCE_DIR}/assets/icons/hicolor/128x128/apps/miracleirc.png")
set_source_files_properties("${MIRACLE_MOBILE_ICON}" PROPERTIES QT_RESOURCE_ALIAS "miracleirc.png")

qt_add_qml_module(miracle-mobile
    URI MiracleIRC
    VERSION 1.0
    QML_FILES
        qml/Main.qml
        qml/ChatPage.qml
        qml/BufferList.qml
        qml/NickList.qml
        qml/NetworksPage.qml
        qml/NetworkEditor.qml
        qml/Icon.qml
    RESOURCES
        "${MIRACLE_MOBILE_ICON}")

target_link_libraries(miracle-mobile PRIVATE
    miracle miracle-net
    Qt6::Core Qt6::Gui Qt6::Network Qt6::Qml Qt6::Quick Qt6::QuickControls2
    miracle_qt_warnings)

# The Android version code must only ever grow. The commit date does, and as
# yyMMddHH it stays under the 2100000000 ceiling until 2099.
if(MIRACLE_BUILD_DATE)
    string(SUBSTRING "${MIRACLE_BUILD_DATE}" 2 8 MIRACLE_ANDROID_VERSION_CODE)
else()
    set(MIRACLE_ANDROID_VERSION_CODE 1)
endif()

set_target_properties(miracle-mobile PROPERTIES
    OUTPUT_NAME miracleirc
    QT_ANDROID_PACKAGE_NAME "io.github.jonaz.miracleirc"
    QT_ANDROID_APP_NAME "MiracleIRC"
    QT_ANDROID_PACKAGE_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/android"
    QT_ANDROID_VERSION_NAME "${MIRACLE_VERSION}"
    QT_ANDROID_VERSION_CODE "${MIRACLE_ANDROID_VERSION_CODE}"
    QT_ANDROID_MIN_SDK_VERSION 28
    QT_ANDROID_TARGET_SDK_VERSION 36
    MACOSX_BUNDLE TRUE
    MACOSX_BUNDLE_GUI_IDENTIFIER "io.github.jonaz.miracleirc"
    MACOSX_BUNDLE_BUNDLE_NAME "MiracleIRC"
    MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}"
    MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}"
    MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/ios/Info.plist.in")

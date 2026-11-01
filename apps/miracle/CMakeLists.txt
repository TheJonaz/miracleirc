find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets Network)

# The CMake target cannot be called "miracle" — that name belongs to the
# static library in libmiracle/. OUTPUT_NAME gives the binary the name users
# actually type.
qt_add_executable(miracle-app
    main.cpp)

# The icon rides in the executable rather than in libmiracle-gui: resources
# compiled into a static library need an explicit Q_INIT_RESOURCE to survive
# the linker, and an executable's do not.
qt_add_resources(miracle-app "icons"
    PREFIX "/"
    BASE "${PROJECT_SOURCE_DIR}/assets"
    FILES
        "${PROJECT_SOURCE_DIR}/assets/icons/hicolor/16x16/apps/miracleirc.png"
        "${PROJECT_SOURCE_DIR}/assets/icons/hicolor/24x24/apps/miracleirc.png"
        "${PROJECT_SOURCE_DIR}/assets/icons/hicolor/32x32/apps/miracleirc.png"
        "${PROJECT_SOURCE_DIR}/assets/icons/hicolor/48x48/apps/miracleirc.png"
        "${PROJECT_SOURCE_DIR}/assets/icons/hicolor/64x64/apps/miracleirc.png"
        "${PROJECT_SOURCE_DIR}/assets/icons/hicolor/128x128/apps/miracleirc.png"
        "${PROJECT_SOURCE_DIR}/assets/icons/hicolor/256x256/apps/miracleirc.png")

# The toolbar icons, likewise in the executable rather than libmiracle-gui,
# for the same reason as above. The artwork is SVG under the GUI library's
# resources; what is embedded is the PNG rendered from it, so the toolbar
# owes nothing to the Qt SVG runtime module.
qt_add_resources(miracle-app "toolbar"
    PREFIX "/"
    BASE "${PROJECT_SOURCE_DIR}/libmiracle-gui/resources"
    FILES
        "${PROJECT_SOURCE_DIR}/libmiracle-gui/resources/icons/connect_24.png"
        "${PROJECT_SOURCE_DIR}/libmiracle-gui/resources/icons/connect_48.png"
        "${PROJECT_SOURCE_DIR}/libmiracle-gui/resources/icons/disconnect_24.png"
        "${PROJECT_SOURCE_DIR}/libmiracle-gui/resources/icons/disconnect_48.png"
        "${PROJECT_SOURCE_DIR}/libmiracle-gui/resources/icons/options_24.png"
        "${PROJECT_SOURCE_DIR}/libmiracle-gui/resources/icons/options_48.png"
        "${PROJECT_SOURCE_DIR}/libmiracle-gui/resources/icons/channels_24.png"
        "${PROJECT_SOURCE_DIR}/libmiracle-gui/resources/icons/channels_48.png"
        "${PROJECT_SOURCE_DIR}/libmiracle-gui/resources/icons/favourites_24.png"
        "${PROJECT_SOURCE_DIR}/libmiracle-gui/resources/icons/favourites_48.png"
        "${PROJECT_SOURCE_DIR}/libmiracle-gui/resources/icons/notes_24.png"
        "${PROJECT_SOURCE_DIR}/libmiracle-gui/resources/icons/notes_48.png"
        "${PROJECT_SOURCE_DIR}/libmiracle-gui/resources/icons/upload_24.png"
        "${PROJECT_SOURCE_DIR}/libmiracle-gui/resources/icons/upload_48.png")

target_link_libraries(miracle-app
    PRIVATE miracle-gui Qt6::Core Qt6::Widgets miracle_qt_warnings)

set_target_properties(miracle-app PROPERTIES OUTPUT_NAME miracle)

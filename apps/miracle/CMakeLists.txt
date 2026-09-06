find_package(Qt6 REQUIRED COMPONENTS Core Widgets)

# The CMake target cannot be called "miracle" — that name belongs to the
# static library in libmiracle/. OUTPUT_NAME gives the binary the name users
# actually type.
qt_add_executable(miracle-app
    main.cpp)

target_link_libraries(miracle-app
    PRIVATE miracle-gui Qt6::Core Qt6::Widgets miracle_qt_warnings)

set_target_properties(miracle-app PROPERTIES OUTPUT_NAME miracle)

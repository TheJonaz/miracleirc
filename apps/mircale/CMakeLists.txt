find_package(Qt6 REQUIRED COMPONENTS Core Widgets)

# The CMake target cannot be called "mircale" — that name belongs to the
# static library in libmircale/. OUTPUT_NAME gives the binary the name users
# actually type.
qt_add_executable(mircale-app
    main.cpp)

target_link_libraries(mircale-app
    PRIVATE mircale-gui Qt6::Core Qt6::Widgets mircale_qt_warnings)

set_target_properties(mircale-app PROPERTIES OUTPUT_NAME mircale)

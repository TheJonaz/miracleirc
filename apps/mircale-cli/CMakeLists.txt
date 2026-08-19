find_package(Qt6 REQUIRED COMPONENTS Core)

qt_add_executable(mircale-cli
    main.cpp)

target_link_libraries(mircale-cli PRIVATE mircale mircale-net Qt6::Core mircale_qt_warnings)

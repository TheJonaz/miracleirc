find_package(Qt6 REQUIRED COMPONENTS Core Network)

qt_add_executable(miracle-cli
    main.cpp)

target_link_libraries(miracle-cli PRIVATE miracle miracle-net Qt6::Core miracle_qt_warnings)

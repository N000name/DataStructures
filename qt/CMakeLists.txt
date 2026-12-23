cmake_minimum_required(VERSION 3.16)
project(railsys_qt LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
add_compile_definitions(QT_NO_KEYWORDS)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})

find_package(Qt5 REQUIRED COMPONENTS Widgets)

add_executable(railsys-qt
    main.cpp
    theme.h
    adminwindow.cpp
    diagram.cpp
    ticketwindow.cpp
)

target_include_directories(railsys-qt PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/../include
)

target_link_libraries(railsys-qt PRIVATE
    Qt5::Widgets
    ${CMAKE_CURRENT_SOURCE_DIR}/../librailsys_core.a
)

cmake_minimum_required(VERSION 3.16)
project(MainlineGreeterStatus LANGUAGES CXX)

find_package(Qt6 6.4 REQUIRED COMPONENTS Core Concurrent DBus Qml)
set(CMAKE_AUTOMOC ON)
add_library(mainlinegreeterstatus MODULE StatusProvider.cpp)
target_compile_features(mainlinegreeterstatus PRIVATE cxx_std_17)
target_link_libraries(mainlinegreeterstatus PRIVATE Qt6::Core Qt6::Concurrent Qt6::DBus Qt6::Qml)

install(TARGETS mainlinegreeterstatus LIBRARY DESTINATION providers/backend)
install(FILES backend/qmldir DESTINATION providers/backend)
install(FILES HardwareStatus.qml DESTINATION providers)

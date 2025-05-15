# CMakeLists.txt
cmake_minimum_required(VERSION 3.16)
project(BalloonTracker LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(CMAKE_AUTOMOC ON)

find_package(Qt6 REQUIRED COMPONENTS Core Widgets)
find_package(nlohmann_json REQUIRED)

add_executable(BalloonTracker main.cpp)

target_link_libraries(BalloonTracker PRIVATE 
    Qt6::Core 
    Qt6::Widgets 
    nlohmann_json::nlohmann_json
    rt   # For shared memory support
)


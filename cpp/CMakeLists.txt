cmake_minimum_required(VERSION 3.0)
project(YOLOv11_Cpp)

set(CMAKE_PREFIX_PATH "$ENV{LIBTORCH_PATH}")
find_package(Torch REQUIRED)
find_package(OpenCV REQUIRED)
message(STATUS "OpenCV libraries: ${OpenCV_LIBS}")

add_executable(yolo_inference yolo_inference.cpp)
target_link_libraries(yolo_inference 
    "${TORCH_LIBRARIES}"
    ${OpenCV_LIBS}
)
set_property(TARGET yolo_inference PROPERTY CXX_STANDARD 17)


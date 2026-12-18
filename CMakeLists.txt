cmake_minimum_required(VERSION 3.0)
project(eternal_backrooms)

find_package(OpenGL REQUIRED)
set (CMAKE_CXX_STANDARD 11)
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")

add_subdirectory(external)

include_directories(
	external/glfw-3.1.2/include/
	external/glm-0.9.7.1/
)

# The two lab programs this project starts from, built as in their labs.
# Each one has its own render/shader.h, so their include folders are kept apart.
# Run them from build/: they load their files from ../lab3/ and ../lab4/.

# Lab 3, part B: a town square at night, lit by one lamp, with shadows
add_executable(lab3_myscene
	lab3/lab3_myscene.cpp
	lab3/render/shader.cpp
)
target_include_directories(lab3_myscene PRIVATE external/ lab3/)
target_link_libraries(lab3_myscene
	${OPENGL_LIBRARY}
	glfw
	glad
)

# Lab 4: the robot animated from motion capture, with linear blend skinning
add_executable(lab4_character
	lab4/lab4_character.cpp
	lab4/render/shader.cpp
)
target_include_directories(lab4_character PRIVATE external/tinygltf-2.9.3/ lab4/)
target_link_libraries(lab4_character
	${OPENGL_LIBRARY}
	glfw
	glad
)

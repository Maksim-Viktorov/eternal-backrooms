cmake_minimum_required(VERSION 3.10)
project(eternal_backrooms)

# Release unless another build type is asked for: the ray tracer needs the optimiser
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
	set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

# Prefer the vendor-neutral OpenGL library (GLVND) on Linux; this also answers CMake's policy warning
set(OpenGL_GL_PREFERENCE GLVND)
find_package(OpenGL REQUIRED)
# Chunks of the maze are built on a worker thread
find_package(Threads REQUIRED)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")

# The bundled GLFW and glad ask for CMake 2.8.12 and 3.0, which CMake 4 refuses;
# this makes CMake 4 treat those requests as 3.5 (older CMake versions ignore it)
set(CMAKE_POLICY_VERSION_MINIMUM 3.5)
add_subdirectory(external)

# Library headers are included as system headers, so the compiler's warnings are only about our own code
include_directories(SYSTEM
	external/glfw-3.1.2/include/
	external/glm-0.9.7.1/
)

# The project's program: the endless maze (src/main.cpp)
add_executable(backrooms
	src/main.cpp
	src/anim/model.cpp
	src/anim/pose.cpp
	src/app/camera.cpp
	src/app/camera_path.cpp
	src/app/flythrough.cpp
	src/app/player.cpp
	src/audio/audio.cpp
	src/audio/soundscape.cpp
	src/audio/synth.cpp
	src/creatures/director.cpp
	src/creatures/monster.cpp
	src/creatures/moths.cpp
	src/creatures/plants.cpp
	src/render/ambient_occlusion.cpp
	src/render/auto_exposure.cpp
	src/render/bloom.cpp
	src/render/gl_helpers.cpp
	src/render/gpu_timers.cpp
	src/render/light_grid.cpp
	src/render/overlay.cpp
	src/render/renderer.cpp
	src/render/shader.cpp
	src/render/shadows.cpp
	src/render/texture.cpp
	src/rt/bvh.cpp
	src/rt/job_pool.cpp
	src/rt/probes.cpp
	src/rt/scene.cpp
	src/rt/shade.cpp
	src/rt/specular.cpp
	src/rt/trace.cpp
	src/world/chunk.cpp
	src/world/chunk_mesh.cpp
	src/world/collision.cpp
	src/world/props.cpp
	src/world/showcase.cpp
	src/world/world.cpp
)
target_include_directories(backrooms PRIVATE src/)
target_include_directories(backrooms SYSTEM PRIVATE external/ external/tinygltf-2.9.3/)
# The folder that holds shaders/ and assets/, built into the program so that it runs from any folder
target_compile_definitions(backrooms PRIVATE PROJECT_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(backrooms
	${OPENGL_LIBRARY}
	glfw
	glad
	miniaudio
	Threads::Threads
)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
	target_compile_options(backrooms PRIVATE -Wall -Wextra)
endif()

# Lab 4: the robot animated from motion capture, with linear blend skinning.
# Kept as submitted until its code moves into the project. Run it from build/: it loads its files from ../lab4/.
# It has its own render/shader.h, so its include folder is kept apart.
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

# Tests: run them with "ctest" in the build folder
enable_testing()
add_executable(collision_test
	tests/collision_test.cpp
	src/app/camera.cpp
	src/app/camera_path.cpp
	src/app/player.cpp
	src/world/collision.cpp
)
target_include_directories(collision_test PRIVATE src/)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
	target_compile_options(collision_test PRIVATE -Wall -Wextra)
endif()
add_test(NAME collision COMMAND collision_test)

# Tests for the maze generator
add_executable(world_test
	tests/world_test.cpp
	src/world/chunk.cpp
	src/world/chunk_mesh.cpp
	src/world/collision.cpp
	src/world/props.cpp
	src/world/showcase.cpp
)
target_include_directories(world_test PRIVATE src/)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
	target_compile_options(world_test PRIVATE -Wall -Wextra)
endif()
add_test(NAME world COMMAND world_test)

# Tests for the ray tracer
add_executable(rt_test
	tests/rt_test.cpp
	src/rt/bvh.cpp
	src/rt/job_pool.cpp
	src/rt/scene.cpp
	src/rt/trace.cpp
	src/world/chunk.cpp
	src/world/chunk_mesh.cpp
	src/world/collision.cpp
	src/world/props.cpp
	src/world/showcase.cpp
)
target_include_directories(rt_test PRIVATE src/)
target_link_libraries(rt_test Threads::Threads)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
	target_compile_options(rt_test PRIVATE -Wall -Wextra)
endif()
add_test(NAME rt COMMAND rt_test)

# Tests for the light probes
add_executable(probe_test
	tests/probe_test.cpp
	src/rt/bvh.cpp
	src/rt/job_pool.cpp
	src/rt/probes.cpp
	src/rt/scene.cpp
	src/rt/shade.cpp
	src/rt/trace.cpp
	src/world/chunk.cpp
	src/world/chunk_mesh.cpp
	src/world/collision.cpp
	src/world/props.cpp
	src/world/showcase.cpp
)
target_include_directories(probe_test PRIVATE src/)
target_link_libraries(probe_test glad Threads::Threads)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
	target_compile_options(probe_test PRIVATE -Wall -Wextra)
endif()
add_test(NAME probes COMMAND probe_test)

# Tests for skeletal animation: the glTF loader, clips, blending and CCD
add_executable(anim_test
	tests/anim_test.cpp
	src/anim/model.cpp
	src/anim/pose.cpp
)
target_include_directories(anim_test PRIVATE src/)
target_include_directories(anim_test SYSTEM PRIVATE external/tinygltf-2.9.3/)
target_compile_definitions(anim_test PRIVATE PROJECT_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
	target_compile_options(anim_test PRIVATE -Wall -Wextra)
endif()
add_test(NAME anim COMMAND anim_test)

# Tests for the creatures (src/creatures/): finding the way in the maze, sight and hearing, and the Hollow's behaviour
add_executable(creature_test
	tests/creature_test.cpp
	src/anim/model.cpp
	src/anim/pose.cpp
	src/creatures/director.cpp
	src/creatures/monster.cpp
	src/creatures/moths.cpp
	src/creatures/plants.cpp
	src/world/chunk.cpp
	src/world/chunk_mesh.cpp
	src/world/collision.cpp
	src/world/props.cpp
	src/world/showcase.cpp
)
target_include_directories(creature_test PRIVATE src/)
target_include_directories(creature_test SYSTEM PRIVATE external/tinygltf-2.9.3/)
target_compile_definitions(creature_test PRIVATE PROJECT_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
	target_compile_options(creature_test PRIVATE -Wall -Wextra)
endif()
add_test(NAME creatures COMMAND creature_test)

# Tests for the sound: the sounds made in code, the engine, the cross-fade, the footsteps, and a mix without a device
add_executable(audio_test
	tests/audio_test.cpp
	src/audio/audio.cpp
	src/audio/soundscape.cpp
	src/audio/synth.cpp
)
target_include_directories(audio_test PRIVATE src/)
target_include_directories(audio_test SYSTEM PRIVATE external/)
target_link_libraries(audio_test miniaudio)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
	target_compile_options(audio_test PRIVATE -Wall -Wextra)
endif()
add_test(NAME audio COMMAND audio_test)

# Tests for the flythrough (--demo): the showcase level, and the camera's way through it
add_executable(demo_test
	tests/demo_test.cpp
	src/app/flythrough.cpp
	src/world/chunk.cpp
	src/world/chunk_mesh.cpp
	src/world/collision.cpp
	src/world/props.cpp
	src/world/showcase.cpp
)
target_include_directories(demo_test PRIVATE src/)
target_compile_definitions(demo_test PRIVATE PROJECT_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
	target_compile_options(demo_test PRIVATE -Wall -Wextra)
endif()
add_test(NAME demo COMMAND demo_test)

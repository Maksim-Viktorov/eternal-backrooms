if(MSVC AND NOT "${MSVC_VERSION}" LESS 1400)
	add_definitions( "/MP" )
endif()

### GLAD ### 

add_subdirectory (glad-3.3)

include_directories(
	glad-3.3/include/
)


### miniaudio ###
# Sound (src/audio/): one C file. On Linux it opens the system's sound library (PulseAudio, ALSA or JACK) when the
# program runs, so it needs no development packages to build, only the dynamic loader and threads.

add_library(miniaudio STATIC miniaudio/miniaudio.c)
target_link_libraries(miniaudio ${CMAKE_DL_LIBS} Threads::Threads)
if(UNIX)
	target_link_libraries(miniaudio m)
endif()


### GLFW ###

add_subdirectory (glfw-3.1.2)

include_directories(
	glfw-3.1.2/include/GLFW/
)

if(${CMAKE_SYSTEM_NAME} MATCHES "Linux")
set(OPENGL_LIBRARY
	${OPENGL_LIBRARY}
	-lGL -lGLU -lXrandr -lXext -lX11 -lrt
	${CMAKE_DL_LIBS}
	${GLFW_LIBRARIES}
)
elseif(${CMAKE_SYSTEM_NAME} MATCHES "Darwin")
set(OPENGL_LIBRARY
	${OPENGL_LIBRARY}
	${CMAKE_DL_LIBS}
	${GLFW_LIBRARIES}
)
endif(${CMAKE_SYSTEM_NAME} MATCHES "Linux")

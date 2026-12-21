#version 330 core

// Text over the picture (src/render/overlay.h): each vertex is placed in pixels from the top left of the screen, with y
// growing downwards, as stb_easy_font gives them

layout(location = 0) in vec2 pixel;

uniform vec2 viewport;    // width and height, in pixels

void main() {
	gl_Position = vec4(2.0 * pixel.x / viewport.x - 1.0, 1.0 - 2.0 * pixel.y / viewport.y, 0.0, 1.0);
}

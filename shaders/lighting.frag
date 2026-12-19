#version 330 core

// The lighting pass: one full-screen triangle that lights every pixel from the G-buffer, in HDR.
// For now the light is still the soft placeholder of M2, which depends only on which way a surface faces.

in vec2 screenUV;
out vec4 hdrColour;

uniform sampler2D gAlbedo;
uniform sampler2D gNormal;
uniform sampler2D gEmission;
uniform sampler2D gDepth;
uniform mat4 inverseViewProjection;    // from the screen back to positions measured from the floating origin
uniform vec3 cameraPosition;

const vec3 haze = vec3(0.23, 0.19, 0.085);    // the colour of the distance, warm and yellow
const float hazeDistance = 45.0;              // metres; see below

vec2 SignNotZero(vec2 v) {
	return vec2(v.x >= 0.0 ? 1.0 : -1.0, v.y >= 0.0 ? 1.0 : -1.0);
}
vec3 OctahedralDecode(vec2 e) {
	vec3 n = vec3(e, 1.0 - abs(e.x) - abs(e.y));
	if (n.z < 0.0) n.xy = (1.0 - abs(n.yx)) * SignNotZero(n.xy);
	return normalize(n);
}

void main() {
	float depth = texture(gDepth, screenUV).r;
	if (depth == 1.0) {
		hdrColour = vec4(haze, 1.0);    // nothing was drawn here
		return;
	}
	// The pixel's position, from its place on the screen and its depth
	vec4 p = inverseViewProjection * vec4(screenUV * 2.0 - 1.0, depth * 2.0 - 1.0, 1.0);
	vec3 position = p.xyz / p.w;

	vec3 albedo = texture(gAlbedo, screenUV).rgb;
	vec3 N = OctahedralDecode(texture(gNormal, screenUV).xy);
	vec3 emission = texture(gEmission, screenUV).rgb;

	// Placeholder light: brightest on floors, darker on ceilings, a little different on each side of a wall
	float facing = 0.62 + 0.18 * N.y + 0.06 * N.x + 0.03 * N.z;
	vec3 colour = albedo * 0.55 * facing + emission;

	// Haze that thickens with distance squared: clear nearby, 18% at 20 m, 55% at 40 m, 96% at 80 m,
	// so the edge of the built maze (at least 80 m away) is never seen
	float d = distance(position, cameraPosition) / hazeDistance;
	colour = mix(haze, colour, exp(-d * d));

	hdrColour = vec4(colour, 1.0);
}

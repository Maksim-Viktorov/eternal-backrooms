#version 330 core

// The debug views (key 6): one of the things the picture is made of, straight to the screen.
// The views are numbered as in render/renderer.h.

in vec2 screenUV;
out vec3 finalColour;

uniform int view;
uniform sampler2D gAlbedo;
uniform sampler2D gNormal;
uniform sampler2D gEmission;
uniform sampler2D gDepth;
uniform sampler2D flashlightDepth;     // the shadow maps, read without comparison
uniform sampler2DArray panelDepths;
uniform sampler2D occlusion;           // ambient occlusion, at half resolution
uniform bool occlusionOn;
uniform sampler2D bloom;               // the glow, at half resolution: the sum of its six levels
uniform bool bloomOn;
uniform sampler2D specularLayer;       // the ray-traced specular layer, coarser than the picture (see rt/specular.h)
uniform float layerScale;              // pixels along each side of its texels
uniform bool specularDrawn;            // whether it was traced this frame
uniform mat4 inverseViewProjection;
uniform vec3 cameraPosition;
uniform bool flashlightDrawn;          // whether the flashlight's map was drawn this frame
uniform int panelSlotsDrawn;           // bit s is set if slot s of the panels' maps holds a drawn map

const int Albedo = 1, Normals = 2, Roughness = 3, Emission = 4, Depth = 5, AmbientOcclusion = 6, Bloom = 7, ShadowMaps = 8;
const int Specular = 9;

// The near and far planes of the shadow maps, as in render/renderer.cpp and render/shadows.cpp, in metres
const float flashlightNear = 0.1, flashlightFar = 30.0;
const float panelNear = 0.05, panelFar = 7.5;
const vec3 empty = vec3(0.1, 0.1, 0.16);    // a shadow map not drawn

// As in lighting.frag
vec2 SignNotZero(vec2 v) {
	return vec2(v.x >= 0.0 ? 1.0 : -1.0, v.y >= 0.0 ? 1.0 : -1.0);
}
vec3 OctahedralDecode(vec2 e) {
	vec3 n = vec3(e, 1.0 - abs(e.x) - abs(e.y));
	if (n.z < 0.0) n.xy = (1.0 - abs(n.yx)) * SignNotZero(n.xy);
	return normalize(n);
}

// From a depth in a perspective camera's depth map (0..1) back to the distance along its view, in metres
float LinearDepth(float depth, float near, float far) {
	float z = depth * 2.0 - 1.0;
	return 2.0 * near * far / (far + near - z * (far - near));
}

// Near is white, `far` metres and beyond is black
float Nearness(float distance, float far) {
	return 1.0 - clamp(distance / far, 0.0, 1.0);
}

// The shadow maps, laid out in pixels: the flashlight's map in a big square on the left, and the panels' maps on the
// right, in two columns of twelve slots, each slot a row of its five faces (down, +x, -x, +z, -z)
vec3 ShadowMapAtlas() {
	vec2 size = vec2(textureSize(gDepth, 0));
	vec2 pixel = gl_FragCoord.xy;
	float margin = 0.02 * size.y;
	float side = size.y - 2.0 * margin;
	vec2 inFlashlight = (pixel - margin) / side;
	if (inFlashlight == clamp(inFlashlight, 0.0, 1.0)) {
		if (!flashlightDrawn) return empty;
		return vec3(Nearness(LinearDepth(texture(flashlightDepth, inFlashlight).r, flashlightNear, flashlightFar), flashlightFar));
	}

	// The grid of faces, from its top left corner, with half a face's gap between its two columns
	float left = side + 2.0 * margin;
	float tile = min((size.x - left - margin) / 10.5, side / 12.0);
	vec2 inGrid = vec2(pixel.x - left, size.y - margin - pixel.y) / tile;
	if (inGrid.x >= 5.0) {
		if (inGrid.x < 5.5) return vec3(0.0);
		inGrid.x -= 0.5;
	}
	ivec2 cell = ivec2(floor(inGrid));
	if (inGrid.x < 0.0 || inGrid.y < 0.0 || cell.x >= 10 || cell.y >= 12) return vec3(0.0);
	vec2 inTile = inGrid - vec2(cell);
	if (min(inTile.x, inTile.y) * tile < 1.0) return vec3(0.0);    // a line of one pixel between the faces
	int slot = cell.y + 12 * (cell.x / 5);
	int face = cell.x - 5 * (cell.x / 5);
	if (((panelSlotsDrawn >> slot) & 1) == 0) return empty;
	vec2 uv = vec2(inTile.x, 1.0 - inTile.y);    // a face's first row is its bottom one
	float depth = texture(panelDepths, vec3(uv, float(slot * 5 + face))).r;
	return vec3(Nearness(LinearDepth(depth, panelNear, panelFar), panelFar));
}

void main() {
	if (view == ShadowMaps) {
		finalColour = ShadowMapAtlas();
		return;
	}
	if (view == Bloom) {    // a picture of the screen, not of the G-buffer, so it covers where nothing was drawn too
		vec3 g = bloomOn ? texture(bloom, screenUV).rgb / 6.0 : vec3(0.0);    // the mean of the six levels
		finalColour = pow(g / (1.0 + g), vec3(1.0 / 2.2));                   // tone mapped, as the glow is HDR
		return;
	}
	if (view == Specular) {    // what the ray tracer saw, tone mapped; black where it traced nothing
		vec4 s = specularDrawn ? texelFetch(specularLayer, ivec2(gl_FragCoord.xy / layerScale), 0) : vec4(0.0);
		vec3 c = s.a > 0.0 ? s.rgb : vec3(0.0);
		finalColour = pow(c / (1.0 + c), vec3(1.0 / 2.2));
		return;
	}
	float depth = texture(gDepth, screenUV).r;
	if (depth == 1.0) {
		finalColour = vec3(0.0);    // nothing was drawn here
		return;
	}
	vec4 normalRoughness = texture(gNormal, screenUV);
	if (view == Albedo) {
		finalColour = pow(texture(gAlbedo, screenUV).rgb, vec3(1.0 / 2.2));    // with gamma, as the texture looked
	} else if (view == Normals) {
		finalColour = OctahedralDecode(normalRoughness.xy) * 0.5 + 0.5;       // x is red, y green, z blue
	} else if (view == Roughness) {
		finalColour = vec3(normalRoughness.z);                               // smooth is black, rough is white
	} else if (view == AmbientOcclusion) {
		finalColour = vec3(occlusionOn ? texture(occlusion, screenUV).r : 1.0);    // open is white, hidden is black
	} else if (view == Emission) {
		vec3 e = texture(gEmission, screenUV).rgb;
		finalColour = pow(e / (1.0 + e), vec3(1.0 / 2.2));                   // tone mapped, as the panels are HDR
	} else {
		vec4 p = inverseViewProjection * vec4(screenUV * 2.0 - 1.0, depth * 2.0 - 1.0, 1.0);
		finalColour = vec3(Nearness(distance(p.xyz / p.w, cameraPosition), 40.0));    // one chunk away is black
	}
}

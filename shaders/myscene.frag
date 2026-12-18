#version 330 core

in vec3 worldPosition;
in vec3 worldNormal;
in vec2 uv;

out vec3 finalColor;

uniform vec3 lightPosition;
uniform vec3 lightIntensity;

// Shadow mapping
uniform mat4 lightSpaceMatrix;
uniform sampler2D shadowMap;

// The texture of the object being drawn
uniform sampler2D textureSampler;

const float PI = 3.14159265;
const float exposure = PI;
const float gamma = 2.2;
const vec3 ambient = vec3(0.02, 0.02, 0.04);    // faint blue light from the night sky, the same everywhere

void main()
{
	// Surface colour from the texture. Image files store gamma-encoded (sRGB) colours,
	// so undo the gamma first: the lighting has to work on linear values.
	vec3 color = pow(texture(textureSampler, uv).rgb, vec3(gamma));

	// Lambertian surface lit by one point light, as in box.frag
	vec3 N = normalize(worldNormal);
	vec3 toLight = lightPosition - worldPosition;
	float r2 = dot(toLight, toLight);
	vec3 L = toLight / sqrt(r2);
	float cosTheta = max(dot(N, L), 0.0);

	vec3 irradiance = lightIntensity * cosTheta / r2;
	vec3 radiance = color / PI * irradiance;

	// Shadow, as in box.frag
	vec4 lightSpacePosition = lightSpaceMatrix * vec4(worldPosition, 1.0);
	vec3 p = lightSpacePosition.xyz / lightSpacePosition.w;
	p = p * 0.5 + 0.5;
	vec2 shadowUV = p.xy;       // not called uv here: uv is the texture coordinate of the object
	float depth = p.z;

	float shadow = 1.0;
	bool insideShadowMap = lightSpacePosition.w > 0.0
		&& shadowUV.x >= 0.0 && shadowUV.x <= 1.0 && shadowUV.y >= 0.0 && shadowUV.y <= 1.0 && depth <= 1.0;
	if (insideShadowMap) {
		float existingDepth = texture(shadowMap, shadowUV).r;
		shadow = (depth >= existingDepth + 1e-3) ? 0.2 : 1.0;
	}
	radiance *= shadow;

	// Ambient light (lecture 06, slide 45): a small constant, so the parts the lamp cannot reach are not pitch black
	radiance += color * ambient;

	// Tone mapping and gamma, as in box.frag
	vec3 v = exposure * radiance;
	vec3 c = v / (1.0 + v);
	finalColor = pow(c, vec3(1.0 / gamma));
}

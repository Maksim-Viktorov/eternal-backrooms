#version 330 core

// Input
layout(location = 0) in vec3 vertexPosition;
layout(location = 1) in vec3 vertexNormal;
layout(location = 2) in vec2 vertexUV;
layout(location = 3) in vec4 jointIndices;  // JOINTS_0: the 4 joints that move this vertex
layout(location = 4) in vec4 jointWeights;  // WEIGHTS_0: how much each of them counts (they add up to 1)

// Output data, to be interpolated for each fragment
out vec3 worldPosition;
out vec3 worldNormal;

uniform mat4 MVP;
uniform mat4 jointMatrices[25];  // one per joint: global transform x inverse bind matrix

void main() {
    // Linear blend skinning: the weighted sum of the 4 joint matrices.
    // The joint indices arrive as floats (the C++ code uploads them with glVertexAttribPointer),
    // so they are converted to int to index the array.
    mat4 skinMatrix =
        jointWeights.x * jointMatrices[int(jointIndices.x)] +
        jointWeights.y * jointMatrices[int(jointIndices.y)] +
        jointWeights.z * jointMatrices[int(jointIndices.z)] +
        jointWeights.w * jointMatrices[int(jointIndices.w)];

    vec4 skinnedPosition = skinMatrix * vec4(vertexPosition, 1.0);

    // Transform vertex
    gl_Position =  MVP * skinnedPosition;

    // World-space geometry 
    worldPosition = skinnedPosition.xyz;
    worldNormal = normalize(mat3(skinMatrix) * vertexNormal);
}

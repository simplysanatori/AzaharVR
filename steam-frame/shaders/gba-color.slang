#version 450

// Warm Handheld LCD Colour Correction (GBA profi200 gamma 2.2 matrix, Public Domain)
#pragma parameter STRENGTH "Strength" 1.0 0.0 1.0 0.05

layout(push_constant) uniform Push {
    vec4 SourceSize;
    vec4 OutputSize;
    float STRENGTH;
} params;

layout(std140, set = 0, binding = 0) uniform UBO {
    mat4 MVP;
} global;

#pragma stage vertex
layout(location = 0) in vec4 Position;
layout(location = 1) in vec2 TexCoord;
layout(location = 0) out vec2 vTexCoord;

void main() {
    gl_Position = global.MVP * Position;
    vTexCoord = TexCoord;
}

#pragma stage fragment
layout(location = 0) in vec2 vTexCoord;
layout(location = 0) out vec4 FragColor;
layout(set = 0, binding = 2) uniform sampler2D Source;

void main() {
    vec3 srgb = texture(Source, vTexCoord).rgb;
    vec3 lin = pow(max(srgb, vec3(0.0)), vec3(2.2));
    const mat3 m = mat3(
        0.905,  0.100,  0.1575,
        0.195,  0.650,  0.1425,
       -0.100,  0.250,  0.700);
    vec3 corr = pow(clamp(m * (lin * 0.91), 0.0, 1.0), vec3(1.0 / 2.2));
    FragColor = vec4(mix(srgb, corr, clamp(params.STRENGTH, 0.0, 1.0)), 1.0);
}

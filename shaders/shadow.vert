#version 450

layout(set = 1, binding = 0) uniform ModelUBO {
    mat4 model;
} model;

layout(push_constant) uniform ShadowPC {
    mat4 lightVP;
} pc;

layout(location = 0) in vec3 inPosition;

void main() {
    gl_Position = pc.lightVP * model.model * vec4(inPosition, 1.0);
}
#version 450
#extension GL_ARB_separate_shader_objects : enable

// Variants: XBMC_MULTI adds the second texture coordinate

layout(push_constant) uniform PushConstants {
    mat4 proj;
} pc;

layout(location = 0) in vec3 inPosition;
layout(location = 1) in vec4 inColor;
#if defined(XBMC_MULTI)
layout(location = 2) in vec2 inTexCoord0;
layout(location = 3) in vec2 inTexCoord1;
#else
layout(location = 2) in vec2 inTexCoord0;
#endif

layout(location = 0) out vec4 fragColor;
layout(location = 1) out vec2 fragTexCoord0;
#if defined(XBMC_MULTI)
layout(location = 2) out vec2 fragTexCoord1;
#endif

void main() {
    gl_Position = pc.proj * vec4(inPosition, 1.0);
    fragColor = inColor;
    fragTexCoord0 = inTexCoord0;
#if defined(XBMC_MULTI)
    fragTexCoord1 = inTexCoord1;
#endif
}

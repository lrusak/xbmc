#version 450

/*
 *  Copyright (C) 2026 Team Kodi
 *  This file is part of Kodi - https://kodi.tv
 *
 *  SPDX-License-Identifier: GPL-2.0-or-later
 *  See LICENSES/README.md for more information.
 */

// Variants: XBMC_YUV420 converts the planes Y, Cb and Cr of three textures, XBMC_YUV converts a
// Y'CbCr image that the sampler gives as it is (Cr, Y, Cb in R, G, B), XBMC_FONTS takes the
// alpha of the texture, XBMC_NOBLEND ignores the colour, XBMC_MULTI multiplies a second
// texture, XBMC_BLENDCOLOR also multiplies the colour

layout(binding = 1) uniform sampler2D texSampler0;
#if defined(XBMC_MULTI) || defined(XBMC_YUV420)
layout(binding = 2) uniform sampler2D texSampler1;
#endif
#if defined(XBMC_YUV420)
layout(binding = 3) uniform sampler2D texSampler2;
#endif

layout(location = 0) in vec4 fragColor;
layout(location = 1) in vec2 fragTexCoord0;
#if defined(XBMC_MULTI)
layout(location = 2) in vec2 fragTexCoord1;
#endif

layout(location = 0) out vec4 outColor;

#if defined(XBMC_YUV) || defined(XBMC_YUV420)
layout(push_constant) uniform PushConstants {
    layout(offset = 64) mat4 yuvMat;
} pc;
#endif

void main() {
#if defined(XBMC_YUV420)
    vec4 yuv = vec4(texture(texSampler0, fragTexCoord0).r,
                    texture(texSampler1, fragTexCoord0).r,
                    texture(texSampler2, fragTexCoord0).r,
                    1.0);
    outColor = vec4((pc.yuvMat * yuv).rgb, fragColor.a);
#elif defined(XBMC_YUV)
    vec3 raw = texture(texSampler0, fragTexCoord0).rgb;
    outColor = vec4((pc.yuvMat * vec4(raw.g, raw.b, raw.r, 1.0)).rgb, fragColor.a);
#elif defined(XBMC_FONTS)
    outColor.rgb = fragColor.rgb;
    outColor.a = texture(texSampler0, fragTexCoord0).a * fragColor.a;
#elif defined(XBMC_MULTI)
    outColor = texture(texSampler0, fragTexCoord0) * texture(texSampler1, fragTexCoord1);
#if defined(XBMC_BLENDCOLOR)
    outColor *= fragColor;
#endif
#elif defined(XBMC_NOBLEND)
    outColor = texture(texSampler0, fragTexCoord0);
#else
    outColor = texture(texSampler0, fragTexCoord0) * fragColor;
#endif
}

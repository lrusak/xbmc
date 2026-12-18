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
// texture, XBMC_BLENDCOLOR also multiplies the colour, XBMC_CONVOLUTION_4X4 and XBMC_CONVOLUTION_6X6
// scale the picture with the taps of a table of weights that the second texture holds,
// XBMC_DITHER dithers the color of the video variants with the matrix in binding 4 to the number
// of levels that the fragment constants give (the last element of the matrix of the YUV variants,
// the third of the step of the convolutions), without dither if it is 0

layout(binding = 1) uniform sampler2D texSampler0;
#if defined(XBMC_MULTI) || defined(XBMC_YUV420) || defined(XBMC_CONVOLUTION_4X4) || \
    defined(XBMC_CONVOLUTION_6X6)
layout(binding = 2) uniform sampler2D texSampler1;
#endif
#if defined(XBMC_YUV420)
layout(binding = 3) uniform sampler2D texSampler2;
#endif

#if defined(XBMC_DITHER)
layout(binding = 4) uniform sampler2D ditherSampler;

vec3 dither(vec3 rgb, float levels)
{
    if (levels <= 0.0)
        return rgb;
    // the matrix has values of 12 bits in 16, so the sum is in [0, 1[
    float offset = texelFetch(ditherSampler, ivec2(gl_FragCoord.xy) & 63, 0).r * 16.0;
    return floor(rgb * levels + offset) / levels;
}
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

#if defined(XBMC_CONVOLUTION_4X4) || defined(XBMC_CONVOLUTION_6X6)
// the size of a texel of the picture in x and y
layout(push_constant) uniform ConvolutionConstants {
    layout(offset = 64) vec4 stepxy;
} cc;

vec3 pixel(float x, float y)
{
    return texture(texSampler0, vec2(x, y)).rgb;
}

#endif

#if defined(XBMC_CONVOLUTION_4X4)
vec3 line(float y, vec4 x, vec4 taps)
{
    return pixel(x.r, y) * taps.r + pixel(x.g, y) * taps.g +
           pixel(x.b, y) * taps.b + pixel(x.a, y) * taps.a;
}

vec4 weight(float pos)
{
    vec4 taps = texture(texSampler1, vec2(pos, 0.5));
    // all the taps add up to exactly 1.0, or some distortion can occur
    return taps / (taps.r + taps.g + taps.b + taps.a);
}
#elif defined(XBMC_CONVOLUTION_6X6)
vec3 line(float y, vec3 x1, vec3 x2, vec3 taps1, vec3 taps2)
{
    return pixel(x1.r, y) * taps1.r + pixel(x1.g, y) * taps2.r +
           pixel(x1.b, y) * taps1.g + pixel(x2.r, y) * taps2.g +
           pixel(x2.g, y) * taps1.b + pixel(x2.b, y) * taps2.b;
}

vec3 weight(float pos)
{
    return texture(texSampler1, vec2(pos, 0.5)).rgb;
}
#endif

void main() {
#if defined(XBMC_CONVOLUTION_4X4)
    vec2 texel = cc.stepxy.xy;
    vec2 pos = fragTexCoord0 + texel * 0.5;
    vec2 f = fract(pos / texel);

    vec4 linetaps = weight(1.0 - f.x);
    vec4 columntaps = weight(1.0 - f.y);

    vec2 start = (-1.5 - f) * texel + pos;
    vec4 xpos = vec4(start.x, start.x + texel.x, start.x + texel.x * 2.0, start.x + texel.x * 3.0);

    vec3 rgb = line(start.y, xpos, linetaps) * columntaps.r +
               line(start.y + texel.y, xpos, linetaps) * columntaps.g +
               line(start.y + texel.y * 2.0, xpos, linetaps) * columntaps.b +
               line(start.y + texel.y * 3.0, xpos, linetaps) * columntaps.a;
    outColor = vec4(dither(rgb, cc.stepxy.z), fragColor.a);
#elif defined(XBMC_CONVOLUTION_6X6)
    vec2 texel = cc.stepxy.xy;
    vec2 pos = fragTexCoord0 + texel * 0.5;
    vec2 f = fract(pos / texel);

    vec3 linetaps1 = weight((1.0 - f.x) / 2.0);
    vec3 linetaps2 = weight((1.0 - f.x) / 2.0 + 0.5);
    vec3 columntaps1 = weight((1.0 - f.y) / 2.0);
    vec3 columntaps2 = weight((1.0 - f.y) / 2.0 + 0.5);

    // all the taps add up to exactly 1.0, or some distortion can occur
    float sum = linetaps1.r + linetaps1.g + linetaps1.b + linetaps2.r + linetaps2.g + linetaps2.b;
    linetaps1 /= sum;
    linetaps2 /= sum;
    sum = columntaps1.r + columntaps1.g + columntaps1.b + columntaps2.r + columntaps2.g +
          columntaps2.b;
    columntaps1 /= sum;
    columntaps2 /= sum;

    vec2 start = (-2.5 - f) * texel + pos;
    vec3 xpos1 = vec3(start.x, start.x + texel.x, start.x + texel.x * 2.0);
    vec3 xpos2 = vec3(start.x + texel.x * 3.0, start.x + texel.x * 4.0, start.x + texel.x * 5.0);

    vec3 rgb = line(start.y, xpos1, xpos2, linetaps1, linetaps2) * columntaps1.r +
               line(start.y + texel.y, xpos1, xpos2, linetaps1, linetaps2) * columntaps2.r +
               line(start.y + texel.y * 2.0, xpos1, xpos2, linetaps1, linetaps2) * columntaps1.g +
               line(start.y + texel.y * 3.0, xpos1, xpos2, linetaps1, linetaps2) * columntaps2.g +
               line(start.y + texel.y * 4.0, xpos1, xpos2, linetaps1, linetaps2) * columntaps1.b +
               line(start.y + texel.y * 5.0, xpos1, xpos2, linetaps1, linetaps2) * columntaps2.b;
    outColor = vec4(dither(rgb, cc.stepxy.z), fragColor.a);
#elif defined(XBMC_YUV420)
    vec4 yuv = vec4(texture(texSampler0, fragTexCoord0).r,
                    texture(texSampler1, fragTexCoord0).r,
                    texture(texSampler2, fragTexCoord0).r,
                    1.0);
    outColor = vec4(dither((pc.yuvMat * yuv).rgb, pc.yuvMat[3][3]), fragColor.a);
#elif defined(XBMC_YUV)
    vec3 raw = texture(texSampler0, fragTexCoord0).rgb;
    outColor = vec4(dither((pc.yuvMat * vec4(raw.g, raw.b, raw.r, 1.0)).rgb, pc.yuvMat[3][3]),
                    fragColor.a);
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

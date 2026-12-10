/*
 *  Copyright (C) 2026 Team Kodi
 *  This file is part of Kodi - https://kodi.tv
 *
 *  SPDX-License-Identifier: GPL-2.0-or-later
 *  See LICENSES/README.md for more information.
 */

#include "cores/RetroPlayer/shaders/vulkan/ShaderSlang.h"

#include <gtest/gtest.h>

using namespace KODI::SHADER;

TEST(TestShaderSlang, MembersDeclaredTogetherHaveTheirOwnOffsets)
{
  const auto reflection = SLANG::Reflect(R"(
layout(push_constant) uniform Push
{
  vec4 SourceSize;
  float A, B;
  highp vec2 C;
  float D;
} params;
layout(set = 0, binding = 2) uniform mediump sampler2D Source;
)");

  const auto& members = reflection.pushConstants.members;
  ASSERT_EQ(5u, members.size());
  EXPECT_EQ("A", members[1].name);
  EXPECT_EQ(16u, members[1].offset);
  EXPECT_EQ("B", members[2].name);
  EXPECT_EQ(20u, members[2].offset);
  EXPECT_EQ("C", members[3].name);
  EXPECT_EQ(24u, members[3].offset);
  EXPECT_EQ("D", members[4].name);
  EXPECT_EQ(32u, members[4].offset);

  ASSERT_EQ(1u, reflection.samplers.size());
  EXPECT_EQ("Source", reflection.samplers[0].name);
  EXPECT_EQ(2u, reflection.samplers[0].binding);
}

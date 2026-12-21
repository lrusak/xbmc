/*
 *  Copyright (C) 2026 Team Kodi
 *  This file is part of Kodi - https://kodi.tv
 *
 *  SPDX-License-Identifier: GPL-2.0-or-later
 *  See LICENSES/README.md for more information.
 */

#include "pictures/Picture.h"

#include <cstdint>
#include <cstring>
#include <vector>

#include <gtest/gtest.h>

namespace
{
constexpr uint32_t SIZE = 64;

std::vector<uint8_t> FlatSurface()
{
  std::vector<uint8_t> surface(SIZE * SIZE * 4, 128);
  return surface;
}

bool IsPNG(const std::vector<uint8_t>& data)
{
  return data.size() > 8 && std::memcmp(data.data(), "\x89PNG\r\n\x1a\n", 8) == 0;
}
} // namespace

TEST(TestPicture, ResizeTextureReturnsTheEncodedImage)
{
  std::vector<uint8_t> surface{FlatSurface()};
  uint32_t width = SIZE / 2;
  uint32_t height = SIZE / 2;
  std::vector<uint8_t> result;

  ASSERT_TRUE(CPicture::ResizeTexture("thumb.png", surface.data(), SIZE, SIZE, SIZE * 4, width,
                                      height, result));
  EXPECT_EQ(SIZE / 2, width);
  EXPECT_EQ(SIZE / 2, height);
  EXPECT_TRUE(IsPNG(result));
}

TEST(TestPicture, ResizeTextureWithoutScalingReturnsTheEncodedImage)
{
  std::vector<uint8_t> surface{FlatSurface()};
  uint32_t width = SIZE;
  uint32_t height = SIZE;
  std::vector<uint8_t> result;

  ASSERT_TRUE(CPicture::ResizeTexture("thumb.png", surface.data(), SIZE, SIZE, SIZE * 4, width,
                                      height, result));
  EXPECT_TRUE(IsPNG(result));
}

TEST(TestPicture, ResizeTextureToAnUnsupportedTypeLeavesTheResultEmpty)
{
  std::vector<uint8_t> surface{FlatSurface()};
  uint32_t width = SIZE / 2;
  uint32_t height = SIZE / 2;
  std::vector<uint8_t> result{1, 2, 3};

  EXPECT_FALSE(CPicture::ResizeTexture("thumb.gif", surface.data(), SIZE, SIZE, SIZE * 4, width,
                                       height, result));
  EXPECT_TRUE(result.empty());
}

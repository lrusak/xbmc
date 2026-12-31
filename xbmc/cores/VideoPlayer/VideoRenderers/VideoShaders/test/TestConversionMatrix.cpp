/*
 *  Copyright (C) 2005-2020 Team Kodi
 *  This file is part of Kodi - https://kodi.tv
 *
 *  SPDX-License-Identifier: GPL-2.0-or-later
 *  See LICENSES/README.md for more information.
 */

#include "cores/VideoPlayer/VideoRenderers/VideoShaders/ConversionMatrix.h"
#include "utils/MathUtils.h"

#include <iomanip>
#include <iostream>

#include <gtest/gtest.h>

// clang-format off

namespace
{

constexpr bool DEBUG_PRINT{false};

void DebugPrint(const Matrix3& matrix)
{
  if (!DEBUG_PRINT)
    return;

  std::cout << std::fixed;

  std::cout << "===== Matrix Start =====" << std::endl;

  for (unsigned int i = 0; i < 3; i++)
  {
    std::cout << std::setprecision(10)
              << "{" << matrix[i][0] << ", "
              <<        matrix[i][1] << ", "
              <<        matrix[i][2] << "}," << std::endl;
  }

  std::cout << "===== Matrix End =====" << std::endl;
}

void DebugPrint(const Matrix4& matrix)
{
  if (!DEBUG_PRINT)
    return;

  std::cout << std::fixed;

  std::cout << "===== Matrix Start =====" << std::endl;

  for (unsigned int i = 0; i < 4; i++)
  {
    std::cout << std::setprecision(10)
              << "{" << matrix[i][0] << ", "
              <<        matrix[i][1] << ", "
              <<        matrix[i][2] << ", "
              <<        matrix[i][3] << "}," << std::endl;
  }

  std::cout << "===== Matrix End =====" << std::endl;
}

template<uint8_t Order>
bool CompareMatrices(CMatrix<Order>& matrixA, CMatrix<Order>& matrixB, float threshold)
{
  bool result = true;
  for (unsigned int i = 0; i < Order; i++)
  {
    for (unsigned int j = 0; j < Order; j++)
    {
      result &= MathUtils::FloatEquals(matrixA[i][j], matrixB[i][j], threshold);
    }
  }
  return result;
}

std::array<std::array<float, 4>, 4> bt709_8bit =
{{
  {1.1643834114f, 1.1643834114f, 1.1643834114f, 0.0000000000f},
  {0.0000000000f, -0.2132485956f, 2.1124014854f, 0.0000000000f},
  {1.7927408218f, -0.5329092145f, 0.0000000000f, 0.0000000000f},
  {-0.9729449749f, 0.3014826477f, -1.1334021091f, 1.0000000000f}
}};

Matrix4 bt709Mat_8bit(bt709_8bit);

std::array<std::array<float, 4>, 4> bt709_10bit =
{{
  {1.1678080559f, 1.1678080559f, 1.1678080559f, 0.0000000000f},
  {0.0000000000f, -0.2138758004f, 2.1186144352f, 0.0000000000f},
  {1.7980136871f, -0.5344766378f, 0.0000000000f, 0.0000000000f},
  {-0.9729449749f, 0.3014826477f, -1.1334021091f, 1.0000000000f},
}};

Matrix4 bt709Mat_10bit(bt709_10bit);

std::array<std::array<float, 4>, 4> bt709_12bit =
{{
  {1.1686643836f, 1.1686643836f, 1.1686643836f, 0.0000000000f},
  {0.0000000000f, -0.2140326165f, 2.1201679688f, 0.0000000000f},
  {1.7993320313f, -0.5348685540f, 0.0000000000f, 0.0000000000f},
  {-0.9729450750f, 0.3014826655f, -1.1334022179f, 1.0000000000f},
}};

Matrix4 bt709Mat_12bit(bt709_12bit);

std::array<std::array<float, 4>, 4> bt709_16bit =
{{
  {1.1689319349f, 1.1689319349f, 1.1689319349f, 0.0000000000f},
  {0.0000000000f, -0.2140816167f, 2.1206533552f, 0.0000000000f},
  {1.7997439662f, -0.5349910056f, 0.0000000000f, 0.0000000000f},
  {-0.9729450750f, 0.3014826655f, -1.1334022179f, 1.0000000000f},
}};

Matrix4 bt709Mat_16bit(bt709_16bit);

std::array<std::array<float, 4>, 4> bt709_10bit_texture =
{{
  {74.8116378784f, 74.8116378784f, 74.8116378784f, 0.0000000000f},
  {0.0000000000f, -13.7012224197f, 135.7218017578f, 0.0000000000f},
  {115.1836090088f, -34.2394218445f, 0.0000000000f, 0.0000000000f},
  {-0.9729449749f, 0.3014826477f, -1.1334021091f, 1.0000000000f},
}};

Matrix4 bt709Mat_10bit_texture(bt709_10bit_texture);

std::array<std::array<float, 4>, 4> gbr_full =
{{
  {0.0000000000f, 1.0000000000f, 0.0000000000f, 0.0000000000f},
  {0.0000000000f, 0.0000000000f, 1.0000000000f, 0.0000000000f},
  {1.0000000000f, 0.0000000000f, 0.0000000000f, 0.0000000000f},
  {0.0000000000f, 0.0000000000f, 0.0000000000f, 1.0000000000f},
}};

Matrix4 gbrMat_full(gbr_full);

std::array<std::array<float, 4>, 4> gbr_8bit =
{{
  {0.0000000000f, 1.1643835616f, 0.0000000000f, 0.0000000000f},
  {0.0000000000f, 0.0000000000f, 1.1643835616f, 0.0000000000f},
  {1.1643835616f, 0.0000000000f, 0.0000000000f, 0.0000000000f},
  {-0.0730593607f, -0.0730593607f, -0.0730593607f, 1.0000000000f},
}};

Matrix4 gbrMat_8bit(gbr_8bit);

std::array<std::array<float, 4>, 4> gbr_10bit_texture =
{{
  {0.0000000000f, 74.8116438356f, 0.0000000000f, 0.0000000000f},
  {0.0000000000f, 0.0000000000f, 74.8116438356f, 0.0000000000f},
  {74.8116438356f, 0.0000000000f, 0.0000000000f, 0.0000000000f},
  {-0.0730593607f, -0.0730593607f, -0.0730593607f, 1.0000000000f},
}};

Matrix4 gbrMat_10bit_texture(gbr_10bit_texture);

std::array<std::array<float, 3>, 3> bt601_to_bt709 =
{{
  {1.0440435410f, -0.0000000230f, 0.0000000056f},
  {-0.0440433398f, 0.9999997616f, 0.0117934495f},
  {-0.0000000298f, -0.0000000075f, 0.9882065654f},
}};

Matrix3 bt601_to_bt709_Mat(bt601_to_bt709);

std::array<std::array<float, 3>, 3> bt2020_to_bt709 =
{{
  {1.6604905128f, -0.1245504916f, -0.0181507617f},
  {-0.5876411796f, 1.1328998804f, -0.1005788445f},
  {-0.0728498399f, -0.0083493963f, 1.1187294722f},
}};

Matrix3 bt2020_to_bt709_Mat(bt2020_to_bt709);

} // namespace

TEST(TestConvertMatrix, YUV2RGB)
{
  CConvertMatrix convMat;
  convMat.SetSourceColorSpace(AVCOL_SPC_BT709)
         .SetSourceLimitedRange(true);

  convMat.SetDestinationBlack(0.0f)
         .SetDestinationContrast(1.0f)
         .SetDestinationLimitedRange(false);

  Matrix4 yuvMat;

  convMat.SetSourceBitDepth(8)
         .SetSourceTextureBitDepth(8);
  yuvMat = convMat.GetYuvMat();
  DebugPrint(yuvMat);

  EXPECT_TRUE(CompareMatrices(bt709Mat_8bit, yuvMat, 0.0001f));

  convMat.SetSourceBitDepth(10)
         .SetSourceTextureBitDepth(8);
  yuvMat = convMat.GetYuvMat();
  DebugPrint(yuvMat);

  EXPECT_TRUE(CompareMatrices(bt709Mat_10bit, yuvMat, 0.0001f));

  convMat.SetSourceBitDepth(12)
         .SetSourceTextureBitDepth(8);
  yuvMat = convMat.GetYuvMat();
  DebugPrint(yuvMat);

  EXPECT_TRUE(CompareMatrices(bt709Mat_12bit, yuvMat, 0.0001f));

  convMat.SetSourceBitDepth(16)
         .SetSourceTextureBitDepth(8);
  yuvMat = convMat.GetYuvMat();
  DebugPrint(yuvMat);

  EXPECT_TRUE(CompareMatrices(bt709Mat_16bit, yuvMat, 0.0001f));

  convMat.SetSourceBitDepth(10)
         .SetSourceTextureBitDepth(10);
  yuvMat = convMat.GetYuvMat();
  DebugPrint(yuvMat);

  EXPECT_TRUE(CompareMatrices(bt709Mat_10bit_texture, yuvMat, 0.0001f));
}

TEST(TestConvertMatrix, GBR2RGB)
{
  CConvertMatrix convMat;
  convMat.SetSourceRGB(true)
         .SetSourceLimitedRange(false);

  convMat.SetDestinationBlack(0.0f)
         .SetDestinationContrast(1.0f)
         .SetDestinationLimitedRange(false);

  Matrix4 rgbMat;

  convMat.SetSourceBitDepth(8)
         .SetSourceTextureBitDepth(8);
  rgbMat = convMat.GetYuvMat();
  DebugPrint(rgbMat);

  EXPECT_TRUE(CompareMatrices(gbrMat_full, rgbMat, 0.0001f));

  convMat.SetSourceLimitedRange(true);
  rgbMat = convMat.GetYuvMat();
  DebugPrint(rgbMat);

  EXPECT_TRUE(CompareMatrices(gbrMat_8bit, rgbMat, 0.0001f));

  convMat.SetSourceBitDepth(10)
         .SetSourceTextureBitDepth(10);
  rgbMat = convMat.GetYuvMat();
  DebugPrint(rgbMat);

  EXPECT_TRUE(CompareMatrices(gbrMat_10bit_texture, rgbMat, 0.0001f));
}

TEST(TestConvertMatrix, ColorSpaceConversion)
{
  CConvertMatrix convMat;
  Matrix3 primMat;

  convMat.SetSourceColorPrimaries(AVCOL_PRI_BT470BG)
         .SetDestinationColorPrimaries(AVCOL_PRI_BT709);
  primMat = convMat.GetPrimMat();
  DebugPrint(primMat);

  EXPECT_TRUE(CompareMatrices(bt601_to_bt709_Mat, primMat, 0.0001f));

  convMat.SetSourceColorPrimaries(AVCOL_PRI_BT2020)
         .SetDestinationColorPrimaries(AVCOL_PRI_BT709);
  primMat = convMat.GetPrimMat();
  DebugPrint(primMat);

  EXPECT_TRUE(CompareMatrices(bt2020_to_bt709_Mat, primMat, 0.0001f));
}

TEST(TestConvertMatrix, HueSaturation)
{
  CConvertMatrix convMat;
  convMat.SetSourceColorSpace(AVCOL_SPC_BT709)
         .SetSourceLimitedRange(true)
         .SetDestinationLimitedRange(false);

  convMat.SetDestinationHue(0.0f)
         .SetDestinationSaturation(1.0f);
  Matrix4 yuvMat = convMat.GetYuvMat();
  EXPECT_TRUE(CompareMatrices(bt709Mat_8bit, yuvMat, 0.0001f));

  // no chroma left, R, G and B must be equal for every input
  convMat.SetDestinationSaturation(0.0f);
  yuvMat = convMat.GetYuvMat();
  DebugPrint(yuvMat);

  for (int i = 0; i < 4; ++i)
  {
    EXPECT_NEAR(yuvMat[i][0], yuvMat[i][1], 0.0001f);
    EXPECT_NEAR(yuvMat[i][0], yuvMat[i][2], 0.0001f);
  }

  // a half turn of the chroma plane is the same as inverting it
  convMat.SetDestinationHue(180.0f)
         .SetDestinationSaturation(1.0f);
  Matrix4 rotated = convMat.GetYuvMat();
  convMat.SetDestinationHue(0.0f)
         .SetDestinationSaturation(-1.0f);
  yuvMat = convMat.GetYuvMat();
  EXPECT_TRUE(CompareMatrices(yuvMat, rotated, 0.0001f));
}

TEST(TestConvertMatrix, HueSaturationGBR)
{
  CConvertMatrix convMat;
  convMat.SetSourceRGB(true)
         .SetSourceColorSpace(AVCOL_SPC_RGB)
         .SetSourceLimitedRange(false)
         .SetDestinationLimitedRange(false);

  convMat.SetDestinationHue(0.0f)
         .SetDestinationSaturation(1.0f);
  Matrix4 rgbMat = convMat.GetYuvMat();
  EXPECT_TRUE(CompareMatrices(gbrMat_full, rgbMat, 0.0001f));

  // no chroma left, R, G and B are the BT.709 luma of the G, B and R input
  convMat.SetDestinationSaturation(0.0f);
  rgbMat = convMat.GetYuvMat();
  DebugPrint(rgbMat);

  const std::array<float, 3> luma = {0.7152f, 0.0722f, 0.2126f};
  for (int i = 0; i < 3; ++i)
  {
    for (int j = 0; j < 3; ++j)
    {
      EXPECT_NEAR(luma[i], rgbMat[i][j], 0.0001f);
    }
  }

  // a half turn of the chroma plane is the same as inverting it
  convMat.SetDestinationHue(180.0f)
         .SetDestinationSaturation(1.0f);
  Matrix4 rotated = convMat.GetYuvMat();
  convMat.SetDestinationHue(0.0f)
         .SetDestinationSaturation(-1.0f);
  rgbMat = convMat.GetYuvMat();
  EXPECT_TRUE(CompareMatrices(rgbMat, rotated, 0.0001f));
}

TEST(TestConvertMatrix, GammaExponent)
{
  EXPECT_FLOAT_EQ(1.0f, CConvertMatrix::GetGammaExponent(50.0f));
  EXPECT_FLOAT_EQ(0.5f, CConvertMatrix::GetGammaExponent(0.0f));
  EXPECT_FLOAT_EQ(2.0f, CConvertMatrix::GetGammaExponent(100.0f));
  EXPECT_FLOAT_EQ(1.0f,
                  CConvertMatrix::GetGammaExponent(30.0f) * CConvertMatrix::GetGammaExponent(70.0f));
}

TEST(TestConvertMatrix, LinearHueSaturation)
{
  const Matrix3x1 coefs = CConvertMatrix::GetRGBYuvCoefs(AVCOL_SPC_BT2020_NCL);
  const std::array<std::array<float, 3>, 3> colors = {{
    {1.0f, 0.0f, 0.0f}, {0.1f, 0.6f, 0.2f}, {0.05f, 0.02f, 0.9f}
  }};

  // the shaders multiply column vectors by the transposed matrix
  const auto apply = [](const Matrix3& mat, const std::array<float, 3>& rgb) {
    std::array<float, 3> out{};
    for (int i = 0; i < 3; ++i)
      for (int j = 0; j < 3; ++j)
        out[i] += mat[j][i] * rgb[j];
    return out;
  };
  const auto luma = [&coefs](const std::array<float, 3>& rgb) {
    return coefs[0] * rgb[0] + coefs[1] * rgb[1] + coefs[2] * rgb[2];
  };

  Matrix3 mat = CConvertMatrix::GetLinearHueSatMat(AVCOL_SPC_BT2020_NCL, 0.0f, 1.0f);
  for (const auto& rgb : colors)
  {
    const auto out = apply(mat, rgb);
    for (int i = 0; i < 3; ++i)
      EXPECT_NEAR(rgb[i], out[i], 0.0001f);
  }

  mat = CConvertMatrix::GetLinearHueSatMat(AVCOL_SPC_BT2020_NCL, 90.0f, 2.0f);
  for (const auto& rgb : colors)
    EXPECT_NEAR(luma(rgb), luma(apply(mat, rgb)), 0.0001f);

  mat = CConvertMatrix::GetLinearHueSatMat(AVCOL_SPC_BT2020_NCL, 0.0f, 0.0f);
  for (const auto& rgb : colors)
  {
    const auto out = apply(mat, rgb);
    for (int i = 0; i < 3; ++i)
      EXPECT_NEAR(luma(rgb), out[i], 0.0001f);
  }
}

// clang-format on

/*
 *  Copyright (C) 2005-2018 Team Kodi
 *  This file is part of Kodi - https://kodi.tv
 *
 *  SPDX-License-Identifier: GPL-2.0-or-later
 *  See LICENSES/README.md for more information.
 */

#include "SlideShowPictureVulkan.h"

#include "guilib/GUITextureVulkan.h"
#include "utils/Geometry.h"

#include <algorithm>
#include <array>

std::unique_ptr<CSlideShowPic> CSlideShowPic::CreateSlideShowPicture()
{
  return std::make_unique<CSlideShowPicVulkan>();
}

void CSlideShowPicVulkan::Render(float* x,
                                 float* y,
                                 CTexture* pTexture,
                                 KODI::UTILS::COLOR::Color color)
{
  if (!pTexture)
  {
    CGUITextureVulkan::DrawQuad(CRect(*std::min_element(x, x + 4), *std::min_element(y, y + 4),
                                      *std::max_element(x, x + 4), *std::max_element(y, y + 4)),
                                color, nullptr, nullptr, 0.0f, true);
    return;
  }

  const auto corners =
      std::to_array<CPoint>({{x[0], y[0]}, {x[1], y[1]}, {x[2], y[2]}, {x[3], y[3]}});
  const CRect texCoords(0.0f, 0.0f,
                        static_cast<float>(pTexture->GetWidth()) / pTexture->GetTextureWidth(),
                        static_cast<float>(pTexture->GetHeight()) / pTexture->GetTextureHeight());
  CGUITexture::DrawTexturedQuad(corners, texCoords, color, *pTexture, 0.0f);
}

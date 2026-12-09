/*
 *  Copyright (C) 2005-2018 Team Kodi
 *  This file is part of Kodi - https://kodi.tv
 *
 *  SPDX-License-Identifier: GPL-2.0-or-later
 *  See LICENSES/README.md for more information.
 */

#pragma once

#include "OverlayRenderer.h"

#include <memory>
#include <vector>

#include <glm/glm.hpp>

class CDVDOverlayImage;
class CDVDOverlaySpu;

namespace OVERLAY
{

class COverlayTextureVulkan : public COverlay
{
public:
  /*! \brief Create the overlay for rendering
   *  \param o The overlay image
   *  \param rSource The video source rect size
   */
  explicit COverlayTextureVulkan(const CDVDOverlayImage& o, CRect& rSource);
  explicit COverlayTextureVulkan(const CDVDOverlaySpu& o);
  ~COverlayTextureVulkan() override;

  void Render(SRenderState& state) override;

private:
  struct GpuTexture;
  std::unique_ptr<GpuTexture> m_texture;
  bool m_premultiplied{false};
};

class COverlayGlyphVulkan : public COverlay
{
public:
  COverlayGlyphVulkan(ASS_Image* images, float width, float height);
  ~COverlayGlyphVulkan() override;

  void Render(SRenderState& state) override;

private:
  struct Vertex
  {
    glm::vec2 pos;
    glm::vec2 texCoord;
    glm::vec4 color;
  };

  struct GpuTexture;
  std::unique_ptr<GpuTexture> m_texture;

  //! \brief Four vertices per glyph, positions relative to the screen
  std::vector<Vertex> m_vertex;
};

} // namespace OVERLAY

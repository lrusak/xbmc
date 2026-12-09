/*
 *  Copyright (C) 2005-2018 Team Kodi
 *  This file is part of Kodi - https://kodi.tv
 *
 *  SPDX-License-Identifier: GPL-2.0-or-later
 *  See LICENSES/README.md for more information.
 */

#include "OverlayRendererVulkan.h"

#include "OverlayRendererUtil.h"
#include "ServiceBroker.h"
#include "cores/VideoPlayer/DVDCodecs/Overlay/DVDOverlayImage.h"
#include "cores/VideoPlayer/DVDCodecs/Overlay/DVDOverlaySSA.h"
#include "cores/VideoPlayer/DVDCodecs/Overlay/DVDOverlaySpu.h"
#include "rendering/vulkan/RenderSystemVulkan.h"
#include "rendering/vulkan/VertexBuffer.h"
#include "rendering/vulkan/VulkanResources.h"
#include "rendering/vulkan/VulkanShader.h"
#include "utils/log.h"

#include <array>
#include <cmath>

using namespace KODI::RENDERING::VULKAN;
using namespace OVERLAY;

namespace
{
CRenderSystemVulkan& GetRenderSystem()
{
  return *static_cast<CRenderSystemVulkan*>(CServiceBroker::GetRenderSystem());
}
} // namespace

//! \brief An image with the descriptors and the indices to draw it
struct COverlayTextureVulkan::GpuTexture
{
  KODI::RENDERING::VULKAN::CVulkanUnique<vk::raii::Image> image;
  KODI::RENDERING::VULKAN::CVulkanUnique<vk::raii::DeviceMemory> memory;
  KODI::RENDERING::VULKAN::CVulkanUnique<vk::raii::ImageView> view;
  KODI::RENDERING::VULKAN::CVulkanUnique<vk::raii::Buffer> indexBuffer;
  KODI::RENDERING::VULKAN::CVulkanUnique<vk::raii::DeviceMemory> indexBufferMemory;
  KODI::RENDERING::VULKAN::CVulkanUnique<vk::raii::DescriptorPool> descriptorPool;
  KODI::RENDERING::VULKAN::CVulkanUnique<vk::raii::DescriptorSet> descriptorSet;

  ~GpuTexture()
  {
    // the set is freed to the pool
    descriptorSet.reset();
  }
};

struct COverlayGlyphVulkan::GpuTexture
{
  KODI::RENDERING::VULKAN::CVulkanUnique<vk::raii::Image> image;
  KODI::RENDERING::VULKAN::CVulkanUnique<vk::raii::DeviceMemory> memory;
  KODI::RENDERING::VULKAN::CVulkanUnique<vk::raii::ImageView> view;
  KODI::RENDERING::VULKAN::CVulkanUnique<vk::raii::Buffer> indexBuffer;
  KODI::RENDERING::VULKAN::CVulkanUnique<vk::raii::DeviceMemory> indexBufferMemory;
  KODI::RENDERING::VULKAN::CVulkanUnique<vk::raii::DescriptorPool> descriptorPool;
  KODI::RENDERING::VULKAN::CVulkanUnique<vk::raii::DescriptorSet> descriptorSet;

  ~GpuTexture() { descriptorSet.reset(); }
};

namespace
{
template<typename Texture>
void CreateTexture(Texture& texture,
                   VULKANSHADER method,
                   uint32_t width,
                   uint32_t height,
                   vk::Format format,
                   vk::ComponentMapping components,
                   uint32_t pitch,
                   unsigned char* pixels,
                   size_t quads)
{
  auto& device = GetRenderSystem().GetDevice();
  auto& shader = GetRenderSystem().GetShader(method);

  std::tie(texture.image, texture.memory) = device.GetResources().CreateImage(
      vk::Extent2D(width, height), format, vk::ImageTiling::eOptimal,
      vk::ImageUsageFlagBits::eTransferDst | vk::ImageUsageFlagBits::eSampled,
      vk::MemoryPropertyFlagBits::eDeviceLocal);
  texture.view = device.GetResources().CreateImageView(*texture.image, format, components);

  // the pitch is in texels, the last row ends with the picture
  const size_t bytesPerPixel = format == vk::Format::eR8Unorm ? 1 : 4;
  const size_t size = (static_cast<size_t>(pitch) * (height - 1) + width) * bytesPerPixel;
  device.GetResources().UploadImage(*texture.image, vk::Extent2D(width, height), pixels, size,
                                    pitch);

  std::tie(texture.indexBuffer, texture.indexBufferMemory) =
      device.GetResources().CreateUniqueIndexBuffer(quads * 6);
  std::vector<uint16_t> indices;
  for (size_t i = 0; i < quads; i++)
  {
    const auto first = static_cast<uint16_t>(4 * i);
    indices.insert(indices.end(),
                   {first, static_cast<uint16_t>(first + 1), static_cast<uint16_t>(first + 2),
                    static_cast<uint16_t>(first + 1), static_cast<uint16_t>(first + 3),
                    static_cast<uint16_t>(first + 2)});
  }
  device.GetResources().UpdateIndexBuffer(*texture.indexBufferMemory, indices);

  texture.descriptorPool = shader.CreateUniqueDescriptorPool();
  texture.descriptorSet = shader.CreateUniqueDescriptorSet(*texture.descriptorPool);
  shader.UpdateDescriptorWrites(*texture.descriptorSet, **texture.view, **texture.view);
}

template<typename Texture>
void DrawQuads(Texture& texture,
               VULKANSHADER method,
               const std::vector<KODI::RENDERING::VULKAN::Vertex>& vertices,
               uint32_t indexCount,
               bool premultiplied = false)
{
  auto& device = GetRenderSystem().GetDevice();
  auto& shader = GetRenderSystem().GetShader(method);

  vk::Buffer vertexBuffer;
  vk::DeviceSize vertexOffset{0};
  if (!device.AllocateFrameVertices(vertices, vertexBuffer, vertexOffset))
  {
    CLog::LogF(LOGWARNING, "the vertex buffer of the frame is full");
    return;
  }

  shader.SetAlpha(true, premultiplied);

  auto& commandBuffer = device.AcquireFrameCommandBuffer();
  shader.RecordDraw(commandBuffer, **texture.descriptorSet, vertexBuffer, vertexOffset,
                    **texture.indexBuffer, indexCount);
  device.AddFrameCommandBuffer(commandBuffer);
}
} // namespace

std::shared_ptr<COverlay> COverlay::Create(const CDVDOverlayImage& o, CRect& rSource)
{
  return std::make_shared<COverlayTextureVulkan>(o, rSource);
}

COverlayTextureVulkan::COverlayTextureVulkan(const CDVDOverlayImage& o, CRect& rSource)
  : m_texture(std::make_unique<GpuTexture>())
{
  if (o.palette.empty())
  {
    CreateTexture(*m_texture, VULKANSHADER::TEXTURE, o.width, o.height, vk::Format::eB8G8R8A8Unorm,
                  {}, o.linesize / 4, const_cast<unsigned char*>(o.pixels.data()), 1);
  }
  else
  {
    std::vector<uint32_t> rgba(static_cast<size_t>(o.width) * o.height);
    m_premultiplied = true;
    convert_rgba(o, m_premultiplied, rgba);
    CreateTexture(*m_texture, VULKANSHADER::TEXTURE, o.width, o.height, vk::Format::eB8G8R8A8Unorm,
                  {}, o.width, reinterpret_cast<unsigned char*>(rgba.data()), 1);
  }

  if (o.source_width > 0 && o.source_height > 0)
  {
    m_pos = POSITION_RELATIVE;
    m_x = (0.5f * o.width + o.x) / o.source_width;
    m_y = (0.5f * o.height + o.y) / o.source_height;

    const float subRatio{static_cast<float>(o.source_width) / o.source_height};
    const float vidRatio{rSource.Width() / rSource.Height()};

    // We always consider aligning 4/3 subtitles to the video,
    // for example SD DVB subtitles (4/3) must be stretched on fullhd video

    if (std::fabs(subRatio - vidRatio) < 0.001f || IsSquareResolution(subRatio))
    {
      m_align = ALIGN_VIDEO;
      m_width = static_cast<float>(o.width) / o.source_width;
      m_height = static_cast<float>(o.height) / o.source_height;
    }
    else
    {
      // We should have a re-encoded/cropped (removed black bars) video source.
      // Then we cannot align to video otherwise the subtitles will be deformed
      // better align to screen by keeping the aspect-ratio.
      m_align = ALIGN_SCREEN_AR;
      m_width = static_cast<float>(o.width);
      m_height = static_cast<float>(o.height);
      m_source_width = static_cast<float>(o.source_width);
      m_source_height = static_cast<float>(o.source_height);
    }
  }
  else
  {
    m_align = ALIGN_VIDEO;
    m_pos = POSITION_ABSOLUTE;
    m_x = static_cast<float>(o.x);
    m_y = static_cast<float>(o.y);
    m_width = static_cast<float>(o.width);
    m_height = static_cast<float>(o.height);
  }
}

std::shared_ptr<COverlay> COverlay::Create(const CDVDOverlaySpu& o)
{
  return std::make_shared<COverlayTextureVulkan>(o);
}

COverlayTextureVulkan::COverlayTextureVulkan(const CDVDOverlaySpu& o)
  : m_texture(std::make_unique<GpuTexture>())
{
  int min_x, max_x, min_y, max_y;
  std::vector<uint32_t> rgba(static_cast<size_t>(o.width) * o.height);

  m_premultiplied = true;
  convert_rgba(o, m_premultiplied, min_x, max_x, min_y, max_y, rgba);

  // the image is the used part of the converted one
  const uint32_t width = max_x - min_x;
  const uint32_t height = max_y - min_y;
  std::vector<uint32_t> used(static_cast<size_t>(width) * height);
  for (uint32_t y = 0; y < height; y++)
    std::copy_n(rgba.data() + min_x + (min_y + y) * o.width, width, used.data() + y * width);

  CreateTexture(*m_texture, VULKANSHADER::TEXTURE, width, height, vk::Format::eB8G8R8A8Unorm, {},
                width, reinterpret_cast<unsigned char*>(used.data()), 1);

  m_align = ALIGN_VIDEO;
  m_pos = POSITION_ABSOLUTE;
  m_x = static_cast<float>(min_x + o.x);
  m_y = static_cast<float>(min_y + o.y);
  m_width = static_cast<float>(max_x - min_x);
  m_height = static_cast<float>(max_y - min_y);
}

COverlayTextureVulkan::~COverlayTextureVulkan() = default;

void COverlayTextureVulkan::Render(SRenderState& state)
{
  CRect rd;
  if (m_pos == POSITION_RELATIVE)
  {
    rd.SetRect(state.x - state.width * 0.5f, state.y - state.height * 0.5f,
               state.x + state.width * 0.5f, state.y + state.height * 0.5f);
  }
  else
  {
    rd.SetRect(state.x, state.y, state.x + state.width, state.y + state.height);
  }

  const auto x = std::to_array({rd.x1, rd.x1, rd.x2, rd.x2});
  const auto y = std::to_array({rd.y1, rd.y2, rd.y1, rd.y2});
  const auto u = std::to_array({0.0f, 0.0f, 1.0f, 1.0f});
  const auto v = std::to_array({0.0f, 1.0f, 0.0f, 1.0f});

  std::vector<KODI::RENDERING::VULKAN::Vertex> vertices(4);
  for (int i = 0; i < 4; i++)
  {
    vertices[i].pos = glm::vec3(x[i], y[i], 0.0f);
    vertices[i].color = glm::vec4(1.0f);
    vertices[i].texCoord0 = glm::vec2(u[i], v[i]);
    vertices[i].texCoord1 = glm::vec2(0.0f);
  }

  DrawQuads(*m_texture, VULKANSHADER::TEXTURE, vertices, 6, m_premultiplied);
}

std::shared_ptr<COverlay> COverlay::Create(ASS_Image* images, float width, float height)
{
  return std::make_shared<COverlayGlyphVulkan>(images, width, height);
}

COverlayGlyphVulkan::COverlayGlyphVulkan(ASS_Image* images, float width, float height)
{
  m_width = 1.0;
  m_height = 1.0;
  m_align = ALIGN_SCREEN;
  m_pos = POSITION_RELATIVE;
  m_x = 0.0f;
  m_y = 0.0f;

  SQuads quads;
  if (!convert_quad(images, quads, static_cast<int>(width)))
    return;

  m_texture = std::make_unique<GpuTexture>();

  // the shader reads the coverage from alpha, the atlas holds it in red
  vk::ComponentMapping components;
  components.setA(vk::ComponentSwizzle::eR);
  CreateTexture(*m_texture, VULKANSHADER::FONTS, quads.size_x, quads.size_y, vk::Format::eR8Unorm,
                components, quads.size_x, quads.texture.data(), quads.quad.size());

  const float scaleU = 1.0f / quads.size_x;
  const float scaleV = 1.0f / quads.size_y;
  const float scaleX = 1.0f / width;
  const float scaleY = 1.0f / height;

  m_vertex.reserve(quads.quad.size() * 4);
  for (const SQuad& q : quads.quad)
  {
    const glm::vec4 color(q.r / 255.0f, q.g / 255.0f, q.b / 255.0f, q.a / 255.0f);

    // top left, bottom left, top right, bottom right
    m_vertex.push_back({{q.x * scaleX, q.y * scaleY}, {q.u * scaleU, q.v * scaleV}, color});
    m_vertex.push_back(
        {{q.x * scaleX, (q.y + q.h) * scaleY}, {q.u * scaleU, (q.v + q.h) * scaleV}, color});
    m_vertex.push_back(
        {{(q.x + q.w) * scaleX, q.y * scaleY}, {(q.u + q.w) * scaleU, q.v * scaleV}, color});
    m_vertex.push_back({{(q.x + q.w) * scaleX, (q.y + q.h) * scaleY},
                        {(q.u + q.w) * scaleU, (q.v + q.h) * scaleV},
                        color});
  }
}

COverlayGlyphVulkan::~COverlayGlyphVulkan() = default;

void COverlayGlyphVulkan::Render(SRenderState& state)
{
  if (!m_texture || m_vertex.empty())
    return;

  std::vector<KODI::RENDERING::VULKAN::Vertex> vertices(m_vertex.size());
  for (size_t i = 0; i < m_vertex.size(); i++)
  {
    vertices[i].pos = glm::vec3(state.x + m_vertex[i].pos.x * state.width,
                                state.y + m_vertex[i].pos.y * state.height, 0.0f);
    vertices[i].color = m_vertex[i].color;
    vertices[i].texCoord0 = m_vertex[i].texCoord;
    vertices[i].texCoord1 = glm::vec2(0.0f);
  }

  DrawQuads(*m_texture, VULKANSHADER::FONTS, vertices,
            static_cast<uint32_t>(m_vertex.size() / 4 * 6));
}

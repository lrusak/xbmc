/*
 *  Copyright (C) 2026 Team Kodi
 *  This file is part of Kodi - https://kodi.tv
 *
 *  SPDX-License-Identifier: GPL-2.0-or-later
 *  See LICENSES/README.md for more information.
 */

#include "GUIQuadDrawerVulkan.h"

#include "ServiceBroker.h"
#include "TextureVulkan.h"
#include "rendering/vulkan/RenderSystemVulkan.h"
#include "rendering/vulkan/VertexBuffer.h"
#include "rendering/vulkan/VulkanResources.h"
#include "rendering/vulkan/VulkanShader.h"
#include "utils/log.h"
#include "windowing/WinSystem.h"

#include <tuple>
#include <vector>

using namespace KODI::RENDERING::VULKAN;

CGUIQuadDrawerVulkan::CGUIQuadDrawerVulkan() = default;
CGUIQuadDrawerVulkan::~CGUIQuadDrawerVulkan() = default;

glm::vec4 CGUIQuadDrawerVulkan::GetChannels(KODI::UTILS::COLOR::Color color)
{
  return glm::vec4(static_cast<float>((color >> 16) & 0xFF) / 255.0f,
                   static_cast<float>((color >> 8) & 0xFF) / 255.0f,
                   static_cast<float>((color >> 0) & 0xFF) / 255.0f,
                   static_cast<float>((color >> 24) & 0xFF) / 255.0f);
}

void CGUIQuadDrawerVulkan::DrawQuad(const CRect& rect,
                                    KODI::UTILS::COLOR::Color color,
                                    CTexture* texture,
                                    const CRect* texCoords,
                                    const float depth,
                                    const bool blending)
{
  if (texture)
  {
    CLog::LogF(LOGDEBUG, "drawing a texture is not supported");
    return;
  }

  const float x[4] = {rect.x1, rect.x2, rect.x2, rect.x1};
  const float y[4] = {rect.y1, rect.y1, rect.y2, rect.y2};
  Draw(x, y, color, depth, blending, STENCIL_LAYER::NONE);
}

void CGUIQuadDrawerVulkan::DrawStencilQuad(const CRect& rect, const STENCIL_LAYER mask)
{
  if (mask == STENCIL_LAYER::INVALID || mask == STENCIL_LAYER::NONE)
    return;

  // the rectangle is in the coordinates of the control, so it follows the transformation of the GUI
  const CGraphicContext& context = CServiceBroker::GetWinSystem()->GetGfxContext();
  const float rx[4] = {rect.x1, rect.x2, rect.x2, rect.x1};
  const float ry[4] = {rect.y1, rect.y1, rect.y2, rect.y2};
  float x[4];
  float y[4];
  for (int i = 0; i < 4; i++)
  {
    x[i] = context.ScaleFinalXCoord(rx[i], ry[i]);
    y[i] = context.ScaleFinalYCoord(rx[i], ry[i]);
  }
  Draw(x, y, 0xFFFFFFFF, 0.0f, false, mask);
}

void CGUIQuadDrawerVulkan::Draw(const float (&x)[4],
                                const float (&y)[4],
                                KODI::UTILS::COLOR::Color color,
                                const float depth,
                                const bool blending,
                                const STENCIL_LAYER stencilWrite)
{
  auto* renderSystem = static_cast<CRenderSystemVulkan*>(CServiceBroker::GetRenderSystem());
  auto& device = renderSystem->GetDevice();
  auto& shader = renderSystem->GetShader(VULKANSHADER::TEXTURE);

  if (!m_indexBuffer)
  {
    m_whiteTexture = std::make_unique<CTextureVulkan>(1, 1, XB_FMT_A8R8G8B8);
    const uint8_t white[4] = {0xFF, 0xFF, 0xFF, 0xFF};
    m_whiteTexture->LoadFromMemory(1, 1, 4, XB_FMT_A8R8G8B8, true, white);
    m_whiteTexture->LoadToGPU();

    std::tie(m_indexBuffer, m_indexBufferMemory) = device.GetResources().CreateUniqueIndexBuffer(6);
    device.GetResources().UpdateIndexBuffer(*m_indexBufferMemory, {0, 1, 2, 2, 3, 0});

    m_descriptorPool = shader.CreateUniqueDescriptorPool();
    m_descriptorSet = shader.CreateUniqueDescriptorSet(*m_descriptorPool);
    const vk::ImageView view = *m_whiteTexture->GetImageView();
    shader.UpdateDescriptorWrites(*m_descriptorSet, view, view);
  }

  const glm::vec4 channels = GetChannels(color);
  Vertex quad[4];
  for (int i = 0; i < 4; i++)
  {
    quad[i].pos = glm::vec3(x[i], y[i], depth);
    quad[i].color = channels;
    quad[i].texCoord0 = glm::vec2(0.0f);
    quad[i].texCoord1 = glm::vec2(0.0f);
  }
  const std::vector<Vertex> vertices(std::begin(quad), std::end(quad));

  vk::Buffer vertexBuffer;
  vk::DeviceSize vertexOffset{0};
  if (!device.AllocateFrameVertices(vertices, vertexBuffer, vertexOffset))
  {
    CLog::LogF(LOGWARNING, "the vertex buffer of the frame is full");
    return;
  }

  shader.SetAlpha(blending);

  auto& commandBuffer = device.AcquireFrameCommandBuffer();
  shader.RecordDraw(commandBuffer, **m_descriptorSet, vertexBuffer, vertexOffset, **m_indexBuffer,
                    6, nullptr, stencilWrite);
  device.AddFrameCommandBuffer(commandBuffer);
}

void CGUIQuadDrawerVulkan::DrawTexturedQuad(const CPoint corners[4],
                                            const CRect& texCoords,
                                            KODI::UTILS::COLOR::Color color,
                                            CTexture& texture,
                                            const float depth)
{
  auto& vulkanTexture = static_cast<CTextureVulkan&>(texture);
  vulkanTexture.LoadToGPU();

  auto* renderSystem = static_cast<CRenderSystemVulkan*>(CServiceBroker::GetRenderSystem());
  auto& device = renderSystem->GetDevice();
  auto& shader = renderSystem->GetShader(VULKANSHADER::TEXTURE);

  if (!m_texturedIndexBuffer)
  {
    std::tie(m_texturedIndexBuffer, m_texturedIndexBufferMemory) =
        device.GetResources().CreateUniqueIndexBuffer(6);
    device.GetResources().UpdateIndexBuffer(*m_texturedIndexBufferMemory, {0, 1, 2, 2, 3, 0});
  }

  // the texture can be reloaded, which destroys the view the descriptors were written with
  TexturedQuadDescriptors& descriptors = m_texturedQuads[&texture];
  const vk::ImageView view = *vulkanTexture.GetImageView();
  if (!descriptors.set || descriptors.view != view)
  {
    descriptors.set.reset();
    descriptors.pool = shader.CreateUniqueDescriptorPool();
    descriptors.set = shader.CreateUniqueDescriptorSet(*descriptors.pool);
    descriptors.view = view;
    shader.UpdateDescriptorWrites(*descriptors.set, view, view);
  }

  const glm::vec4 channels = GetChannels(color);
  const glm::vec2 uv[4] = {{texCoords.x1, texCoords.y1},
                           {texCoords.x2, texCoords.y1},
                           {texCoords.x2, texCoords.y2},
                           {texCoords.x1, texCoords.y2}};
  std::vector<Vertex> vertices(4);
  for (int i = 0; i < 4; i++)
  {
    vertices[i].pos = glm::vec3(corners[i].x, corners[i].y, depth);
    vertices[i].color = channels;
    vertices[i].texCoord0 = uv[i];
    vertices[i].texCoord1 = glm::vec2(0.0f);
  }

  vk::Buffer vertexBuffer;
  vk::DeviceSize vertexOffset{0};
  if (!device.AllocateFrameVertices(vertices, vertexBuffer, vertexOffset))
  {
    CLog::LogF(LOGWARNING, "the vertex buffer of the frame is full");
    return;
  }

  shader.SetAlpha(true);

  auto& commandBuffer = device.AcquireFrameCommandBuffer();
  shader.RecordDraw(commandBuffer, **descriptors.set, vertexBuffer, vertexOffset,
                    **m_texturedIndexBuffer, 6);
  device.AddFrameCommandBuffer(commandBuffer);
}

void CGUIQuadDrawerVulkan::Release()
{
  m_texturedQuads.clear();
  m_texturedIndexBuffer.reset();
  m_texturedIndexBufferMemory.reset();

  // the set is freed to the pool
  m_descriptorSet.reset();
  m_descriptorPool.reset();
  m_indexBuffer.reset();
  m_indexBufferMemory.reset();
  m_whiteTexture.reset();
}

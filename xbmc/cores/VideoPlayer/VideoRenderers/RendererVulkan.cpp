/*
 *  Copyright (C) 2010-2018 Team Kodi
 *  This file is part of Kodi - https://kodi.tv
 *
 *  SPDX-License-Identifier: GPL-2.0-or-later
 *  See LICENSES/README.md for more information.
 */

#include "RendererVulkan.h"

#include "RenderFactory.h"
#include "ServiceBroker.h"
#include "VideoShaders/ConversionMatrix.h"
#include "cores/VideoPlayer/Buffers/VideoBuffer.h"
#include "cores/VideoPlayer/DVDCodecs/Video/DVDVideoCodec.h"
#include "cores/VideoPlayer/Interface/TimingConstants.h"
#include "rendering/vulkan/RenderSystemVulkan.h"
#include "rendering/vulkan/VertexBuffer.h"
#include "rendering/vulkan/VulkanResources.h"
#include "rendering/vulkan/VulkanShader.h"
#include "settings/DisplaySettings.h"
#include "utils/log.h"

#include <algorithm>

using namespace KODI::RENDERING::VULKAN;

CBaseRenderer* CRendererVulkan::Create(CVideoBuffer* buffer)
{
  return new CRendererVulkan();
}

bool CRendererVulkan::Register()
{
  VIDEOPLAYER::CRendererFactory::RegisterRenderer("default", CRendererVulkan::Create);
  return true;
}

CRendererVulkan::~CRendererVulkan()
{
  UnInit();
}

bool CRendererVulkan::Configure(const VideoPicture& picture, float fps, unsigned int orientation)
{
  m_format = picture.videoBuffer->GetFormat();
  if (m_format != AV_PIX_FMT_YUV420P)
  {
    CLog::LogF(LOGERROR, "unsupported pixel format {}", static_cast<int>(m_format));
    return false;
  }

  m_sourceWidth = picture.iWidth;
  m_sourceHeight = picture.iHeight;
  m_renderOrientation = orientation;
  m_fps = fps;

  CalculateFrameAspectRatio(picture.iDisplayWidth, picture.iDisplayHeight);
  SetViewMode(m_videoSettings.m_ViewMode);
  ManageRenderArea();

  // the images are created with the size of the pictures
  for (auto& buffer : m_buffers)
    DeleteImages(buffer);

  m_configured = true;
  return true;
}

bool CRendererVulkan::ConfigChanged(const VideoPicture& picture)
{
  return picture.videoBuffer->GetFormat() != m_format;
}

void CRendererVulkan::AddVideoPicture(const VideoPicture& picture, int index)
{
  Buffer& buffer = m_buffers[index];
  if (buffer.videoBuffer)
  {
    CLog::LogF(LOGERROR, "unreleased video buffer");
    buffer.videoBuffer->Release();
  }

  buffer.videoBuffer = picture.videoBuffer;
  buffer.videoBuffer->Acquire();
  buffer.loaded = false;
  buffer.colorSpace = picture.color_space;
  buffer.fullRange = picture.color_range == 1;
}

void CRendererVulkan::ReleaseBuffer(int idx)
{
  Buffer& buffer = m_buffers[idx];
  if (buffer.videoBuffer)
  {
    buffer.videoBuffer->Release();
    buffer.videoBuffer = nullptr;
  }
}

bool CRendererVulkan::Flush(bool saveBuffers)
{
  UnInit();
  return false;
}

void CRendererVulkan::UnInit()
{
  for (size_t i = 0; i < m_buffers.size(); i++)
  {
    ReleaseBuffer(static_cast<int>(i));
    DeleteImages(m_buffers[i]);
  }

  m_scaler.Reset();
  m_indexBuffer.reset();
  m_indexBufferMemory.reset();
  m_configured = false;
}

void CRendererVulkan::Update()
{
  if (m_configured)
    ManageRenderArea();
}

CRenderInfo CRendererVulkan::GetRenderInfo()
{
  CRenderInfo info;
  info.max_buffer_size = NUM_BUFFERS;
  return info;
}

bool CRendererVulkan::Supports(ERENDERFEATURE feature) const
{
  switch (feature)
  {
    case RENDERFEATURE_STRETCH:
    case RENDERFEATURE_ZOOM:
    case RENDERFEATURE_VERTICAL_SHIFT:
    case RENDERFEATURE_PIXEL_RATIO:
    case RENDERFEATURE_ROTATION:
      return true;
    default:
      return false;
  }
}

bool CRendererVulkan::Supports(ESCALINGMETHOD method) const
{
  return method == VS_SCALINGMETHOD_LINEAR || method == VS_SCALINGMETHOD_NEAREST ||
         CVideoScalerVulkan::Supports(method);
}

void CRendererVulkan::DeleteImages(Buffer& buffer)
{
  buffer.descriptorSet.reset();
  buffer.descriptorPool.reset();
  for (size_t i = 0; i < buffer.images.size(); i++)
  {
    buffer.views[i].reset();
    buffer.images[i].reset();
    buffer.memory[i].reset();
  }
}

void CRendererVulkan::CreateImages(Buffer& buffer)
{
  auto* renderSystem = static_cast<CRenderSystemVulkan*>(CServiceBroker::GetRenderSystem());
  auto& device = renderSystem->GetDevice();

  for (size_t i = 0; i < buffer.images.size(); i++)
  {
    // chroma planes are half the size, rounded up
    const uint32_t width = i == 0 ? m_sourceWidth : (m_sourceWidth + 1) / 2;
    const uint32_t height = i == 0 ? m_sourceHeight : (m_sourceHeight + 1) / 2;

    std::tie(buffer.images[i], buffer.memory[i]) = device.GetResources().CreateImage(
        vk::Extent2D(width, height), vk::Format::eR8Unorm, vk::ImageTiling::eOptimal,
        vk::ImageUsageFlagBits::eTransferDst | vk::ImageUsageFlagBits::eSampled,
        vk::MemoryPropertyFlagBits::eDeviceLocal);
    buffer.views[i] =
        device.GetResources().CreateImageView(*buffer.images[i], vk::Format::eR8Unorm);
  }

  CreateDescriptors(buffer);
}

void CRendererVulkan::CreateDescriptors(Buffer& buffer)
{
  auto* renderSystem = static_cast<CRenderSystemVulkan*>(CServiceBroker::GetRenderSystem());
  auto& shader = renderSystem->GetShader(VULKANSHADER::VIDEO_YUV420);

  // a set that frames in flight use is not written again, the old one goes with its frames
  buffer.descriptorSet.reset();
  buffer.descriptorPool = shader.CreateUniqueDescriptorPool();
  buffer.descriptorSet = shader.CreateUniqueDescriptorSet(*buffer.descriptorPool);
  buffer.nearest = m_videoSettings.m_ScalingMethod == VS_SCALINGMETHOD_NEAREST;
  shader.UpdateDescriptorWrites(*buffer.descriptorSet, **buffer.views[0], **buffer.views[1],
                                **buffer.views[2], buffer.nearest);
}

void CRendererVulkan::Upload(Buffer& buffer)
{
  auto* renderSystem = static_cast<CRenderSystemVulkan*>(CServiceBroker::GetRenderSystem());
  auto& device = renderSystem->GetDevice();

  uint8_t* planes[YuvImage::MAX_PLANES];
  int strides[YuvImage::MAX_PLANES];
  buffer.videoBuffer->GetPlanes(planes);
  buffer.videoBuffer->GetStrides(strides);

  for (size_t i = 0; i < buffer.images.size(); i++)
  {
    const uint32_t width = i == 0 ? m_sourceWidth : (m_sourceWidth + 1) / 2;
    const uint32_t height = i == 0 ? m_sourceHeight : (m_sourceHeight + 1) / 2;
    const vk::Extent3D extent(width, height, 1);

    device.GetResources().CopyRegion(*buffer.images[i], extent, extent, vk::Offset3D(0, 0, 0),
                                     vk::Format::eR8Unorm, planes[i], strides[i]);
  }

  buffer.loaded = true;
}

void CRendererVulkan::RenderUpdate(
    int index, int index2, bool clear, unsigned int flags, unsigned int alpha)
{
  if (!m_configured)
    return;

  Buffer& buffer = m_buffers[index2 >= 0 ? index2 : index];
  if (!buffer.videoBuffer)
    return;

  auto* renderSystem = static_cast<CRenderSystemVulkan*>(CServiceBroker::GetRenderSystem());
  auto& device = renderSystem->GetDevice();
  auto& shader = renderSystem->GetShader(VULKANSHADER::VIDEO_YUV420);

  ManageRenderArea();

  if (!buffer.images[0])
    CreateImages(buffer);
  else if (buffer.nearest != (m_videoSettings.m_ScalingMethod == VS_SCALINGMETHOD_NEAREST))
    CreateDescriptors(buffer);

  if (!buffer.loaded)
    Upload(buffer);

  if (!m_indexBuffer)
  {
    std::tie(m_indexBuffer, m_indexBufferMemory) = device.GetResources().CreateUniqueIndexBuffer(6);
    device.GetResources().UpdateIndexBuffer(*m_indexBufferMemory, {0, 1, 2, 2, 3, 0});
  }

  const float u1 = m_sourceRect.x1 / m_sourceWidth;
  const float u2 = m_sourceRect.x2 / m_sourceWidth;
  const float v1 = m_sourceRect.y1 / m_sourceHeight;
  const float v2 = m_sourceRect.y2 / m_sourceHeight;
  const float u[4] = {u1, u2, u2, u1};
  const float v[4] = {v1, v1, v2, v2};

  std::vector<Vertex> vertices(4);
  for (int i = 0; i < 4; i++)
  {
    vertices[i].pos = glm::vec3(m_rotatedDestCoords[i].x, m_rotatedDestCoords[i].y, 0.0f);
    vertices[i].color = glm::vec4(1.0f, 1.0f, 1.0f, static_cast<float>(alpha) / 255.0f);
    vertices[i].texCoord0 = glm::vec2(u[i], v[i]);
    vertices[i].texCoord1 = glm::vec2(0.0f);
  }

  vk::Buffer vertexBuffer;
  vk::DeviceSize vertexOffset{0};
  if (!device.AllocateFrameVertices(vertices, vertexBuffer, vertexOffset))
  {
    CLog::LogF(LOGWARNING, "the vertex buffer of the frame is full");
    return;
  }

  AVColorSpace colorSpace = buffer.colorSpace;
  if (colorSpace == AVCOL_SPC_UNSPECIFIED)
    colorSpace = m_sourceHeight > 576 ? AVCOL_SPC_BT709 : AVCOL_SPC_BT470BG;

  CConvertMatrix convertMatrix;
  convertMatrix.SetSourceColorSpace(colorSpace)
      .SetSourceBitDepth(8)
      .SetSourceTextureBitDepth(8)
      .SetSourceLimitedRange(!buffer.fullRange)
      .SetDestinationLimitedRange(false);
  Matrix4 yuvMatrix = convertMatrix.GetYuvMat();
  glm::mat4 matrix;
  std::copy_n(yuvMatrix.ToRaw(), 16, &matrix[0][0]);
  // the picture is only dithered when it is drawn to the screen
  matrix[3][3] = 0.0f;

  const ESCALINGMETHOD method = m_videoSettings.m_ScalingMethod;
  if (CVideoScalerVulkan::Supports(method) &&
      (m_scaler.IsConfigured(method, m_sourceWidth, m_sourceHeight) ||
       m_scaler.Configure(method, m_sourceWidth, m_sourceHeight)))
  {
    // the picture is drawn as it is to an image of its size, the scaler draws that to the screen
    vk::Buffer sourceBuffer;
    vk::DeviceSize sourceOffset{0};
    if (!device.AllocateFrameVertices(CVideoScalerVulkan::GetSourceVertices(), sourceBuffer,
                                      sourceOffset))
    {
      CLog::LogF(LOGWARNING, "the vertex buffer of the frame is full");
      return;
    }

    shader.SetAlpha(false);
    m_scaler.BeginSourcePass();
    auto& sourceCommands = device.AcquireFrameCommandBuffer();
    shader.RecordDraw(sourceCommands, **buffer.descriptorSet, sourceBuffer, sourceOffset,
                      **m_indexBuffer, 6, &matrix);
    device.AddFrameCommandBuffer(sourceCommands);
    m_scaler.EndSourcePass();

    auto& scalerShader = m_scaler.GetShader();
    const glm::mat4 constants = m_scaler.GetConstants();
    scalerShader.SetAlpha(alpha < 255);
    auto& commandBuffer = device.AcquireFrameCommandBuffer();
    scalerShader.RecordDraw(commandBuffer, m_scaler.GetDescriptorSet(), vertexBuffer, vertexOffset,
                            **m_indexBuffer, 6, &constants);
    device.AddFrameCommandBuffer(commandBuffer);
    return;
  }

  matrix[3][3] = CVideoScalerVulkan::GetDitherLevels();
  shader.SetAlpha(alpha < 255);

  auto& commandBuffer = device.AcquireFrameCommandBuffer();
  shader.RecordDraw(commandBuffer, **buffer.descriptorSet, vertexBuffer, vertexOffset,
                    **m_indexBuffer, 6, &matrix);
  device.AddFrameCommandBuffer(commandBuffer);
}

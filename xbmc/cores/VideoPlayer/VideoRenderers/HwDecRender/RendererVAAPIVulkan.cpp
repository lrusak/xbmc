/*
 *  Copyright (C) 2026 Team Kodi
 *  This file is part of Kodi - https://kodi.tv
 *
 *  SPDX-License-Identifier: GPL-2.0-or-later
 *  See LICENSES/README.md for more information.
 */

#include "RendererVAAPIVulkan.h"

#include "ServiceBroker.h"
#include "cores/VideoPlayer/Buffers/DmaBufIdentity.h"
#include "cores/VideoPlayer/Buffers/VideoBuffer.h"
#include "cores/VideoPlayer/VideoRenderers/RenderFactory.h"
#include "cores/VideoPlayer/VideoRenderers/RendererVulkan.h"
#include "cores/VideoPlayer/VideoRenderers/VideoShaders/ConversionMatrix.h"
#include "rendering/vulkan/RenderSystemVulkan.h"
#include "rendering/vulkan/VertexBuffer.h"
#include "rendering/vulkan/VulkanResources.h"
#include "utils/log.h"

#include <algorithm>
#include <array>

#include <unistd.h>
#include <va/va_drmcommon.h>

using namespace KODI::RENDERING::VULKAN;
using namespace VAAPI;

namespace
{
//! \brief Releases a video buffer once the frames that can sample it are done
class CRetiredVideoBuffer : public IVulkanRetirable
{
public:
  explicit CRetiredVideoBuffer(CVideoBuffer* buffer) : m_buffer(buffer) {}
  ~CRetiredVideoBuffer() override { m_buffer->Release(); }

private:
  CVideoBuffer* m_buffer;
};

CVulkanDevice* GetDevice()
{
  auto* renderSystem = static_cast<CRenderSystemVulkan*>(CServiceBroker::GetRenderSystem());
  return renderSystem ? &renderSystem->GetDevice() : nullptr;
}

//! \brief Export the surface with all planes in a single layer
bool ExportSurface(VADisplay display, VASurfaceID surface, VADRMPRIMESurfaceDescriptor& descriptor)
{
  const VAStatus status = vaExportSurfaceHandle(
      display, surface, VA_SURFACE_ATTRIB_MEM_TYPE_DRM_PRIME_2,
      VA_EXPORT_SURFACE_READ_ONLY | VA_EXPORT_SURFACE_COMPOSED_LAYERS, &descriptor);
  if (status != VA_STATUS_SUCCESS)
  {
    CLog::LogF(LOGWARNING, "vaExportSurfaceHandle failed: {} ({})", vaErrorStr(status), status);
    return false;
  }

  return true;
}

//! \brief False for a picture of the FFmpeg filters, which is in memory
bool HasSurface(CVideoBuffer* buffer)
{
  const auto* picture = dynamic_cast<CVaapiRenderPicture*>(buffer);
  return picture && picture->procPic.videoSurface != VA_INVALID_ID;
}

void CloseObjects(const VADRMPRIMESurfaceDescriptor& descriptor)
{
  for (uint32_t i = 0; i < descriptor.num_objects; i++)
    close(descriptor.objects[i].fd);
}

//! \brief The description of a surface that is in one object and one layer
std::optional<DmaBufDescription> GetDescription(const VADRMPRIMESurfaceDescriptor& descriptor)
{
  if (descriptor.num_objects != 1 || descriptor.num_layers != 1 ||
      descriptor.layers[0].num_planes == 0 || descriptor.layers[0].num_planes > 4)
    return std::nullopt;

  DmaBufDescription description;
  description.fd = descriptor.objects[0].fd;
  description.width = descriptor.width;
  description.height = descriptor.height;
  description.fourcc = descriptor.fourcc;
  description.modifier = descriptor.objects[0].drm_format_modifier;
  for (uint32_t i = 0; i < descriptor.layers[0].num_planes; i++)
    description.planes.push_back({descriptor.layers[0].offset[i], descriptor.layers[0].pitch[i]});
  return description;
}

std::optional<DRMPRIME::DmaBufIdentity> GetIdentity(const VADRMPRIMESurfaceDescriptor& descriptor)
{
  if (descriptor.num_objects != 1 || descriptor.num_layers != 1 ||
      descriptor.layers[0].num_planes == 0 || descriptor.layers[0].num_planes > AV_DRM_MAX_PLANES)
    return std::nullopt;

  DRMPRIME::DmaBufIdentity identity;
  identity.nbObjects = 1;
  if (!DRMPRIME::StatInode(descriptor.objects[0].fd, identity.inode[0]))
    return std::nullopt;
  identity.modifier[0] = descriptor.objects[0].drm_format_modifier;
  identity.width = descriptor.width;
  identity.height = descriptor.height;
  identity.format = descriptor.fourcc;
  identity.nbLayers = 1;
  identity.nbPlanes = static_cast<int>(descriptor.layers[0].num_planes);
  for (uint32_t i = 0; i < descriptor.layers[0].num_planes; i++)
  {
    identity.objectIndex[i] = static_cast<int>(descriptor.layers[0].object_index[i]);
    identity.offset[i] = descriptor.layers[0].offset[i];
    identity.pitch[i] = descriptor.layers[0].pitch[i];
  }
  return identity;
}

//! \brief True if a surface of the format can be exported and imported
bool TestFormat(CVulkanDevice& device, VADisplay display, const VaFormatEntry& entry)
{
  constexpr int width = 1920;
  constexpr int height = 1080;

  VASurfaceAttrib attrib{};
  attrib.flags = VA_SURFACE_ATTRIB_SETTABLE;
  attrib.type = VASurfaceAttribPixelFormat;
  attrib.value.type = VAGenericValueTypeInteger;
  attrib.value.value.i = static_cast<int>(entry.vaFourcc);

  VASurfaceID surface;
  if (vaCreateSurfaces(display, entry.vaRtFormat, width, height, &surface, 1, &attrib, 1) !=
      VA_STATUS_SUCCESS)
    return false;

  bool result = false;
  VADRMPRIMESurfaceDescriptor descriptor;
  if (ExportSurface(display, surface, descriptor))
  {
    if (const auto description = GetDescription(descriptor))
    {
      const auto sampler = CVulkanYcbcrSampler::Create(
          device, description->fourcc, vk::SamplerYcbcrModelConversion::eRgbIdentity,
          vk::SamplerYcbcrRange::eItuFull);
      result = sampler && CVulkanDmaBufImage::Import(device, *description, sampler);
    }
    CloseObjects(descriptor);
  }

  vaDestroySurfaces(display, &surface, 1);
  return result;
}

//! \brief Draws the pictures of the FFmpeg filters
class CRendererVAAPIFramesVulkan : public CRendererVulkan
{
public:
  bool ConfigChanged(const VideoPicture& picture) override
  {
    return HasSurface(picture.videoBuffer);
  }

protected:
  AVPixelFormat GetPixelFormat(CVideoBuffer&) const override { return AV_PIX_FMT_NV12; }
};
} // namespace

CBaseRenderer* CRendererVAAPIVulkan::Create(CVideoBuffer* buffer)
{
  if (!dynamic_cast<CVaapiRenderPicture*>(buffer))
    return nullptr;

  if (!HasSurface(buffer))
    return new CRendererVAAPIFramesVulkan();

  return new CRendererVAAPIVulkan();
}

void CRendererVAAPIVulkan::Register(IVaapiWinSystem* winSystem,
                                    VADisplay vaDpy,
                                    bool& general,
                                    bool& deepColor)
{
  general = deepColor = false;

  CVulkanDevice* device = GetDevice();
  if (!device)
    return;

  int major;
  int minor;
  if (vaInitialize(vaDpy, &major, &minor) != VA_STATUS_SUCCESS)
  {
    vaTerminate(vaDpy);
    return;
  }

  CCapabilities& caps = CDecoder::GetCaps();
  for (const auto& entry : kVaFormatTable)
  {
    if (TestFormat(*device, vaDpy, entry))
      caps.Add(entry.pixFmt);
  }

  CLog::LogF(LOGDEBUG, "VAAPI Vulkan interop: {}", caps.ToString());

  general = caps.Supports(AV_PIX_FMT_NV12);
  deepColor = caps.Supports(AV_PIX_FMT_P010);

  vaTerminate(vaDpy);

  if (general)
  {
    VIDEOPLAYER::CRendererFactory::RegisterRenderer("vaapi", CRendererVAAPIVulkan::Create);
    CDecoder::m_pWinSystem = winSystem;
  }
}

CRendererVAAPIVulkan::~CRendererVAAPIVulkan()
{
  UnInit();
}

bool CRendererVAAPIVulkan::Configure(const VideoPicture& picture,
                                     float fps,
                                     unsigned int orientation)
{
  m_sourceWidth = picture.iWidth;
  m_sourceHeight = picture.iHeight;
  m_renderOrientation = orientation;
  m_fps = fps;

  CalculateFrameAspectRatio(picture.iDisplayWidth, picture.iDisplayHeight);
  SetViewMode(m_videoSettings.m_ViewMode);
  ManageRenderArea();

  m_configured = true;
  return true;
}

bool CRendererVAAPIVulkan::ConfigChanged(const VideoPicture& picture)
{
  return !HasSurface(picture.videoBuffer);
}

void CRendererVAAPIVulkan::AddVideoPicture(const VideoPicture& picture, int index)
{
  Buffer& buffer = m_buffers[index];
  if (buffer.videoBuffer)
  {
    CLog::LogF(LOGERROR, "unreleased video buffer");
    ReleaseBuffer(index);
  }

  buffer.videoBuffer = picture.videoBuffer;
  buffer.videoBuffer->Acquire();
  buffer.surface = nullptr;
  buffer.colorSpace = picture.color_space;
  buffer.fullRange = picture.color_range == 1;
}

void CRendererVAAPIVulkan::ReleaseBuffer(int idx)
{
  Buffer& buffer = m_buffers[idx];
  if (!buffer.videoBuffer)
    return;

  CVideoBuffer* videoBuffer = buffer.videoBuffer;
  buffer.videoBuffer = nullptr;
  buffer.surface = nullptr;

  // a frame in flight can still sample the surface, the decoder must not reuse it until then
  if (CVulkanDevice* device = GetDevice())
  {
    device->Retire(std::make_unique<CRetiredVideoBuffer>(videoBuffer));
  }
  else
  {
    videoBuffer->Release();
  }
}

bool CRendererVAAPIVulkan::Flush(bool saveBuffers)
{
  UnInit();
  return false;
}

void CRendererVAAPIVulkan::ReleaseSurfaces()
{
  for (auto& buffer : m_buffers)
    buffer.surface = nullptr;

  m_cache.TakeAll();

  if (CVulkanDevice* device = GetDevice())
  {
    // the pipelines of the shaders and the images are in use by frames in flight
    device->WaitIdle();
  }

  m_surfaces.clear();
  m_free.clear();
  m_formats.clear();
  m_scaler.Reset();
}

void CRendererVAAPIVulkan::UnInit()
{
  for (size_t i = 0; i < m_buffers.size(); i++)
    ReleaseBuffer(static_cast<int>(i));

  ReleaseSurfaces();

  m_indexBuffer.reset();
  m_indexBufferMemory.reset();
  m_configured = false;
}

void CRendererVAAPIVulkan::Update()
{
  if (m_configured)
    ManageRenderArea();
}

CRenderInfo CRendererVAAPIVulkan::GetRenderInfo()
{
  CRenderInfo info;
  info.max_buffer_size = NUM_BUFFERS;
  return info;
}

bool CRendererVAAPIVulkan::Supports(ERENDERFEATURE feature) const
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

bool CRendererVAAPIVulkan::Supports(ESCALINGMETHOD method) const
{
  return method == VS_SCALINGMETHOD_LINEAR || method == VS_SCALINGMETHOD_NEAREST ||
         CVideoScalerVulkan::Supports(method);
}

CRendererVAAPIVulkan::Format* CRendererVAAPIVulkan::GetFormat(uint32_t fourcc)
{
  if (const auto it = m_formats.find(fourcc); it != m_formats.end())
    return &it->second;

  CVulkanDevice* device = GetDevice();
  if (!device)
    return nullptr;

  // the shader draws the planes as they are and applies the matrix of the picture itself
  Format format;
  format.sampler =
      CVulkanYcbcrSampler::Create(*device, fourcc, vk::SamplerYcbcrModelConversion::eRgbIdentity,
                                  vk::SamplerYcbcrRange::eItuFull, m_nearest);
  if (!format.sampler)
    return nullptr;

  format.shader = std::make_unique<CVulkanShader>(*device, VULKANSHADER::VIDEO_YUV,
                                                  format.sampler->GetSampler());
  format.shader->InitializeShader();

  return &m_formats.emplace(fourcc, std::move(format)).first->second;
}

CRendererVAAPIVulkan::Surface* CRendererVAAPIVulkan::GetSurface(CVaapiRenderPicture& picture)
{
  CVulkanDevice* device = GetDevice();
  if (!device || !picture.valid)
    return nullptr;

  VADRMPRIMESurfaceDescriptor descriptor;
  if (!ExportSurface(picture.vadsp, picture.procPic.videoSurface, descriptor))
    return nullptr;

  const auto identity = GetIdentity(descriptor);
  const auto description = GetDescription(descriptor);
  if (!identity || !description)
  {
    CloseObjects(descriptor);
    return nullptr;
  }

  // the decoder writes the surface again for each picture, the CPU waits for it as the GL path does
  const VAStatus status = vaSyncSurface(picture.vadsp, picture.procPic.videoSurface);
  if (status != VA_STATUS_SUCCESS)
  {
    CLog::LogF(LOGERROR, "vaSyncSurface failed: {} ({})", vaErrorStr(status), status);
    CloseObjects(descriptor);
    return nullptr;
  }

  uint32_t handle = m_cache.Lookup(*identity);
  if (!handle)
  {
    Format* format = GetFormat(description->fourcc);
    if (!format)
    {
      CloseObjects(descriptor);
      return nullptr;
    }

    auto image = CVulkanDmaBufImage::Import(*device, *description, format->sampler);
    CloseObjects(descriptor);
    if (!image)
      return nullptr;

    size_t slot;
    if (!m_free.empty())
    {
      slot = m_free.back();
      m_free.pop_back();
    }
    else
    {
      slot = m_surfaces.size();
      m_surfaces.push_back(std::make_unique<Surface>());
    }

    Surface& surface = *m_surfaces[slot];
    surface.set.reset();
    surface.format = format;
    surface.image = std::move(image);
    surface.pool = format->shader->CreateUniqueDescriptorPool();
    surface.set = format->shader->CreateUniqueDescriptorSet(*surface.pool);
    format->shader->UpdateDescriptorWrites(*surface.set, surface.image->GetView(),
                                           surface.image->GetView());

    handle = static_cast<uint32_t>(slot) + 1;
    m_cache.Insert(*identity, handle);
  }
  else
  {
    CloseObjects(descriptor);
  }

  // what the buffers are using stays, the rest the cache gave up goes
  std::vector<uint32_t> protect{handle};
  for (const Buffer& buffer : m_buffers)
  {
    for (size_t slot = 0; slot < m_surfaces.size(); slot++)
    {
      if (buffer.surface == m_surfaces[slot].get())
        protect.push_back(static_cast<uint32_t>(slot) + 1);
    }
  }
  for (uint32_t doomed : m_cache.Reap(protect))
  {
    Surface& surface = *m_surfaces[doomed - 1];
    surface.set.reset();
    surface.pool.reset();
    surface.image.reset();
    m_free.push_back(doomed - 1);
  }

  return m_surfaces[handle - 1].get();
}

void CRendererVAAPIVulkan::RenderUpdate(
    int index, int index2, bool clear, unsigned int flags, unsigned int alpha)
{
  if (!m_configured)
    return;

  Buffer& buffer = m_buffers[index2 >= 0 ? index2 : index];
  auto* picture = dynamic_cast<CVaapiRenderPicture*>(buffer.videoBuffer);
  if (!picture)
    return;

  CVulkanDevice* device = GetDevice();
  if (!device)
    return;

  // the sampler is part of the imported images and the shaders
  const bool nearest = m_videoSettings.m_ScalingMethod == VS_SCALINGMETHOD_NEAREST;
  if (nearest != m_nearest)
  {
    ReleaseSurfaces();
    m_nearest = nearest;
  }

  if (!buffer.surface)
    buffer.surface = GetSurface(*picture);
  if (!buffer.surface)
    return;

  ManageRenderArea();

  if (!m_indexBuffer)
  {
    std::tie(m_indexBuffer, m_indexBufferMemory) =
        device->GetResources().CreateUniqueIndexBuffer(6);
    device->GetResources().UpdateIndexBuffer(*m_indexBufferMemory, {0, 1, 2, 2, 3, 0});
  }

  // the coordinates are those of the whole surface, which can be larger than the picture, unless
  // the scaler draws the picture to an image of its size first
  const ESCALINGMETHOD method = m_videoSettings.m_ScalingMethod;
  const bool scale = CVideoScalerVulkan::Supports(method) &&
                     (m_scaler.IsConfigured(method, m_sourceWidth, m_sourceHeight) ||
                      m_scaler.Configure(method, m_sourceWidth, m_sourceHeight));
  const vk::Extent2D extent = buffer.surface->image->GetExtent();
  const float width = scale ? static_cast<float>(m_sourceWidth) : static_cast<float>(extent.width);
  const float height =
      scale ? static_cast<float>(m_sourceHeight) : static_cast<float>(extent.height);
  const float u1 = m_sourceRect.x1 / width;
  const float u2 = m_sourceRect.x2 / width;
  const float v1 = m_sourceRect.y1 / height;
  const float v2 = m_sourceRect.y2 / height;
  const auto u = std::to_array({u1, u2, u2, u1});
  const auto v = std::to_array({v1, v1, v2, v2});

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
  if (!device->AllocateFrameVertices(vertices, vertexBuffer, vertexOffset))
  {
    CLog::LogF(LOGWARNING, "the vertex buffer of the frame is full");
    return;
  }

  AVColorSpace colorSpace = buffer.colorSpace;
  if (colorSpace == AVCOL_SPC_UNSPECIFIED)
    colorSpace =
        m_sourceWidth > 1024 || m_sourceHeight >= 600 ? AVCOL_SPC_BT709 : AVCOL_SPC_BT470BG;

  const bool deepColor = picture->procPic.fourcc == VA_FOURCC_P010;

  CConvertMatrix convertMatrix;
  convertMatrix.SetSourceColorSpace(colorSpace)
      .SetSourceBitDepth(deepColor ? 10 : 8)
      .SetSourceTextureBitDepth(deepColor ? 16 : 8)
      .SetSourceLimitedRange(!buffer.fullRange)
      .SetDestinationLimitedRange(false);
  Matrix4 yuvMatrix = convertMatrix.GetYuvMat();
  glm::mat4 matrix;
  std::copy_n(yuvMatrix.ToRaw(), 16, &matrix[0][0]);
  // the picture is only dithered when it is drawn to the screen
  matrix[3][3] = 0.0f;

  device->AddFrameBarrier(buffer.surface->image->GetAcquireBarrier());

  CVulkanShader& shader = *buffer.surface->format->shader;

  if (scale)
  {
    vk::Buffer sourceBuffer;
    vk::DeviceSize sourceOffset{0};
    if (!device->AllocateFrameVertices(
            CVideoScalerVulkan::GetSourceVertices(
                static_cast<float>(m_sourceWidth) / static_cast<float>(extent.width),
                static_cast<float>(m_sourceHeight) / static_cast<float>(extent.height)),
            sourceBuffer, sourceOffset))
    {
      CLog::LogF(LOGWARNING, "the vertex buffer of the frame is full");
      return;
    }

    shader.SetAlpha(false);
    m_scaler.BeginSourcePass();
    auto& sourceCommands = device->AcquireFrameCommandBuffer();
    shader.RecordDraw(sourceCommands, **buffer.surface->set, sourceBuffer, sourceOffset,
                      **m_indexBuffer, 6, &matrix);
    device->AddFrameCommandBuffer(sourceCommands);
    m_scaler.EndSourcePass();

    auto& scalerShader = m_scaler.GetShader();
    const glm::mat4 constants = m_scaler.GetConstants();
    scalerShader.SetAlpha(alpha < 255);
    auto& scalerCommands = device->AcquireFrameCommandBuffer();
    scalerShader.RecordDraw(scalerCommands, m_scaler.GetDescriptorSet(), vertexBuffer, vertexOffset,
                            **m_indexBuffer, 6, &constants);
    device->AddFrameCommandBuffer(scalerCommands);
    return;
  }

  matrix[3][3] = CVideoScalerVulkan::GetDitherLevels();
  shader.SetAlpha(alpha < 255);

  auto& commandBuffer = device->AcquireFrameCommandBuffer();
  shader.RecordDraw(commandBuffer, **buffer.surface->set, vertexBuffer, vertexOffset,
                    **m_indexBuffer, 6, &matrix);
  device->AddFrameCommandBuffer(commandBuffer);
}

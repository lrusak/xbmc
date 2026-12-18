/*
 *  Copyright (C) 2005-2018 Team Kodi
 *  This file is part of Kodi - https://kodi.tv
 *
 *  SPDX-License-Identifier: GPL-2.0-or-later
 *  See LICENSES/README.md for more information.
 */

#include "VulkanDevice.h"

#include "VertexBuffer.h"
#include "VulkanDmaBuf.h"
#include "VulkanResources.h"
#include "filesystem/Directory.h"
#include "filesystem/File.h"
#include "utils/MathUtils.h"
#include "utils/URIUtils.h"
#include "utils/log.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <limits>
#include <memory>
#include <span>
#include <string_view>

using namespace KODI::RENDERING::VULKAN;

namespace
{
constexpr std::string_view PIPELINE_CACHE_PATH = "special://temp/shaders/vulkan/pipeline.cache";

// queues of the graphics family for code that submits on its own
constexpr uint32_t MAX_CORE_QUEUES = 3;

constexpr std::array CORE_EXTENSIONS = {
    VK_KHR_DEDICATED_ALLOCATION_EXTENSION_NAME,
    VK_KHR_GET_MEMORY_REQUIREMENTS_2_EXTENSION_NAME,
    VK_KHR_STORAGE_BUFFER_STORAGE_CLASS_EXTENSION_NAME,
};
} // namespace

CVulkanDevice::CVulkanDevice() = default;

CVulkanDevice::~CVulkanDevice()
{
  WaitIdle();

  SavePipelineCache();

  // the resources, the frame vertex buffers and the stencil attachments retire their GPU objects
  for (auto& frame : m_frameResources)
  {
    frame.vertexBuffer.reset();
    frame.vertexMemory.reset();
  }
  m_resources.reset();
  m_stencilAttachments.clear();
  ReleaseRetired(ReleaseMode::All);
}

void CVulkanDevice::SubmitGraphics(const vk::SubmitInfo& submitInfo, vk::Fence fence)
{
  std::lock_guard lock(m_queueMutex);
  m_graphicsQueue->submit(submitInfo, fence);
}

CVulkanDevice::CoreQueue CVulkanDevice::GetCoreQueue()
{
  if (m_coreQueue && !m_coreSharesGraphicsQueue)
    return {m_coreQueue.get(), m_graphicsQueueFamilyIndex, m_coreQueueIndex, &m_coreQueueMutex};

  return {m_graphicsQueue.get(), m_graphicsQueueFamilyIndex, 0, &m_queueMutex};
}

void CVulkanDevice::WaitIdle()
{
  try
  {
    if (m_device)
    {
      // waiting for the device needs every queue to be unused
      std::scoped_lock lock(m_queueMutex, m_coreQueueMutex);
      m_device->waitIdle();
    }
  }
  catch (const vk::DeviceLostError& err)
  {
    OnDeviceLost(err);
  }

  // the draws recorded for the current frame still need what was retired since it began
  ReleaseRetired(HasFrameCommands() || !m_frameBarriers.empty() ? ReleaseMode::Submitted
                                                                : ReleaseMode::All);
}

void CVulkanDevice::OnDeviceLost(const vk::DeviceLostError& err)
{
  if (!m_deviceLost)
    CLog::Log(LOGERROR, "[VULKAN] the device was lost, nothing is drawn from now on: {}",
              err.what());

  m_deviceLost = true;
  m_imageAcquired = false;
  m_frameSubmitted = false;
  ResetFramePasses();
}

void CVulkanDevice::AddRetired(CVulkanRetired object)
{
  std::lock_guard lock(m_retiredMutex);
  m_retired.push_back({m_frameNumber, std::move(object)});
}

void CVulkanDevice::ReleaseRetired(ReleaseMode mode)
{
  // the frames of the same number and the ones before them are done with their resources
  // once the fence of the frame slot was waited on, which the frame after the next one does
  const uint64_t frameNumber = m_frameNumber;
  auto done = [&](const RetiredObject& retired)
  {
    return mode == ReleaseMode::All || retired.frame + FRAMES_IN_FLIGHT <= frameNumber ||
           (mode == ReleaseMode::Submitted && retired.frame < frameNumber);
  };

  // destroy in the order the objects were retired, a set goes before its pool, and outside
  // of the lock since the destruction of an object can retire others
  std::vector<RetiredObject> released;
  {
    std::lock_guard lock(m_retiredMutex);
    for (auto it = m_retired.begin(); it != m_retired.end();)
    {
      if (done(*it))
      {
        released.push_back(std::move(*it));
        it = m_retired.erase(it);
      }
      else
        ++it;
    }
  }
  for (auto& retired : released)
    retired.object = std::monostate{};
}

void CVulkanDevice::CreatePhysicalDevice(const vk::raii::Instance& instance,
                                         const vk::raii::SurfaceKHR& surface,
                                         uint32_t instanceApiVersion)
{
  // a discrete GPU is preferred over an integrated one, then the order of the driver decides
  const auto rank = [](vk::PhysicalDeviceType type)
  {
    switch (type)
    {
      case vk::PhysicalDeviceType::eDiscreteGpu:
        return 3;
      case vk::PhysicalDeviceType::eIntegratedGpu:
        return 2;
      case vk::PhysicalDeviceType::eVirtualGpu:
        return 1;
      default:
        return 0;
    }
  };

  const vk::raii::PhysicalDevice* best{nullptr};
  auto physicalDevices = instance.enumeratePhysicalDevices();
  for (const auto& candidate : physicalDevices)
  {
    const auto extensions = candidate.enumerateDeviceExtensionProperties();
    const bool swapchain = std::any_of(
        extensions.begin(), extensions.end(), [](const auto& extension)
        { return std::string_view(extension.extensionName) == VK_KHR_SWAPCHAIN_EXTENSION_NAME; });

    const auto families = candidate.getQueueFamilyProperties();
    bool graphics = false;
    bool present = false;
    for (uint32_t i = 0; i < families.size(); i++)
    {
      graphics = graphics || (families[i].queueFlags & vk::QueueFlagBits::eGraphics);
      present = present || candidate.getSurfaceSupportKHR(i, *surface);
    }

    if (!swapchain || !graphics || !present)
      continue;

    if (!best ||
        rank(candidate.getProperties().deviceType) > rank(best->getProperties().deviceType))
      best = &candidate;
  }

  if (!best)
    throw std::runtime_error("no GPU can draw to the surface");

  m_physicalDevice = std::make_unique<vk::raii::PhysicalDevice>(instance, **best);

  m_capabilities = std::make_unique<CVulkanCapabilities>(*m_physicalDevice, instanceApiVersion);
  m_shaderCompiler = std::make_unique<CVulkanShaderCompiler>(m_capabilities->GetApiVersion());
  const vk::PhysicalDeviceProperties& properties = m_capabilities->GetProperties();

  CLog::Log(LOGDEBUG, "[VULKAN] API Version: {}.{}.{}", VK_VERSION_MAJOR(properties.apiVersion),
            VK_VERSION_MINOR(properties.apiVersion), VK_VERSION_PATCH(properties.apiVersion));
  CLog::Log(LOGDEBUG, "[VULKAN] Driver Version: {}.{}.{}",
            VK_VERSION_MAJOR(properties.driverVersion), VK_VERSION_MINOR(properties.driverVersion),
            VK_VERSION_PATCH(properties.driverVersion));
  CLog::Log(LOGDEBUG, "[VULKAN] Vendor ID: {:#4x}", properties.vendorID);
  CLog::Log(LOGDEBUG, "[VULKAN] Device ID: {:#4x}", properties.deviceID);
  CLog::Log(LOGDEBUG, "[VULKAN] Device Type: {}", vk::to_string(properties.deviceType));
  CLog::Log(LOGDEBUG, "[VULKAN] Device Name: {}", properties.deviceName.data());
}

void CVulkanDevice::CreateLogicalDevice(const vk::raii::SurfaceKHR& surface)
{
  m_queueFamilyProperties = m_physicalDevice->getQueueFamilyProperties();

  m_graphicsQueueFamilyIndex =
      std::distance(m_queueFamilyProperties.begin(),
                    std::find_if(m_queueFamilyProperties.begin(), m_queueFamilyProperties.end(),
                                 [](const vk::QueueFamilyProperties& qfp)
                                 { return qfp.queueFlags & vk::QueueFlagBits::eGraphics; }));

  // one queue for both is preferred
  m_presentQueueFamilyIndex = m_graphicsQueueFamilyIndex;
  if (!m_physicalDevice->getSurfaceSupportKHR(m_presentQueueFamilyIndex, *surface))
  {
    for (uint32_t i = 0; i < m_queueFamilyProperties.size(); i++)
    {
      if (m_physicalDevice->getSurfaceSupportKHR(i, *surface))
      {
        m_presentQueueFamilyIndex = i;
        break;
      }
    }
  }

  // the selection only takes a GPU that has it
  m_capabilities->Enable(VK_KHR_SWAPCHAIN_EXTENSION_NAME);

  // importing decoded pictures as dma-bufs
  bool dmaBuf = m_capabilities->GetFeatures().samplerYcbcrConversion;
  for (const char* extension : DMABUF_REQUIRED_EXTENSIONS)
    dmaBuf = dmaBuf && m_capabilities->IsExtensionAvailable(extension);
  if (dmaBuf)
  {
    for (const char* extension : DMABUF_REQUIRED_EXTENSIONS)
      m_capabilities->Enable(extension);
    for (const char* extension : DMABUF_OPTIONAL_EXTENSIONS)
      m_capabilities->Enable(extension);
  }

  // what code that creates its own objects on the device usually asks for
  for (const char* extension : CORE_EXTENSIONS)
    m_capabilities->Enable(extension);

  const std::array<float, MAX_CORE_QUEUES> queuePriorities{0.0f, 0.0f, 0.0f};

  // the other queues are for code that submits on its own and makes its own choice of families
  constexpr vk::QueueFlags queueUses =
      vk::QueueFlagBits::eGraphics | vk::QueueFlagBits::eCompute | vk::QueueFlagBits::eTransfer;
  m_createdQueueCounts.assign(m_queueFamilyProperties.size(), 0);
  std::vector<vk::DeviceQueueCreateInfo> queueCreateInfos;
  for (uint32_t queueFamilyIndex = 0; queueFamilyIndex < m_queueFamilyProperties.size();
       queueFamilyIndex++)
  {
    const auto& family = m_queueFamilyProperties[queueFamilyIndex];
    if (queueFamilyIndex != m_graphicsQueueFamilyIndex &&
        queueFamilyIndex != m_presentQueueFamilyIndex && !(family.queueFlags & queueUses))
      continue;

    m_createdQueueCounts[queueFamilyIndex] = std::min(family.queueCount, MAX_CORE_QUEUES);
    queueCreateInfos.emplace_back(vk::DeviceQueueCreateInfo(
        {}, queueFamilyIndex, m_createdQueueCounts[queueFamilyIndex], queuePriorities.data()));
  }

  // extensions with features of their own that code with its own renderer is known to ask for
  bool provokingVertex = false;
  if (m_capabilities->IsExtensionAvailable(VK_EXT_PROVOKING_VERTEX_EXTENSION_NAME))
  {
    const auto chain =
        m_physicalDevice->getFeatures2<vk::PhysicalDeviceFeatures2,
                                       vk::PhysicalDeviceProvokingVertexFeaturesEXT>();
    provokingVertex =
        chain.get<vk::PhysicalDeviceProvokingVertexFeaturesEXT>().provokingVertexLast == VK_TRUE;
    if (provokingVertex)
      m_capabilities->Enable(VK_EXT_PROVOKING_VERTEX_EXTENSION_NAME);
  }
  bool bufferDeviceAddress = false;
  if (m_capabilities->IsExtensionAvailable(VK_KHR_BUFFER_DEVICE_ADDRESS_EXTENSION_NAME))
  {
    const auto chain =
        m_physicalDevice->getFeatures2<vk::PhysicalDeviceFeatures2,
                                       vk::PhysicalDeviceBufferDeviceAddressFeatures>();
    bufferDeviceAddress =
        chain.get<vk::PhysicalDeviceBufferDeviceAddressFeatures>().bufferDeviceAddress == VK_TRUE;
    if (bufferDeviceAddress)
      m_capabilities->Enable(VK_KHR_BUFFER_DEVICE_ADDRESS_EXTENSION_NAME);
  }

  // features are enabled by chaining their structures, the ones the device has are the ones used
  vk::StructureChain<vk::DeviceCreateInfo, vk::PhysicalDeviceFeatures2,
                     vk::PhysicalDeviceSamplerYcbcrConversionFeatures,
                     vk::PhysicalDeviceProvokingVertexFeaturesEXT,
                     vk::PhysicalDeviceBufferDeviceAddressFeatures>
      deviceCreateInfo;
  deviceCreateInfo.get<vk::PhysicalDeviceProvokingVertexFeaturesEXT>().setProvokingVertexLast(
      provokingVertex);
  deviceCreateInfo.get<vk::PhysicalDeviceBufferDeviceAddressFeatures>().setBufferDeviceAddress(
      bufferDeviceAddress);
  // everything the device has, so code that picks features from what the GPU supports finds
  // them on this device. Robust access costs speed and nobody asks for it by default.
  m_enabledFeatures = m_physicalDevice->getFeatures();
  m_enabledFeatures.setRobustBufferAccess(VK_FALSE);
  deviceCreateInfo.get<vk::PhysicalDeviceFeatures2>().setFeatures(m_enabledFeatures);
  deviceCreateInfo.get<vk::DeviceCreateInfo>()
      .setQueueCreateInfos(queueCreateInfos)
      .setPEnabledExtensionNames(m_capabilities->GetEnabledExtensions());
  deviceCreateInfo.get<vk::PhysicalDeviceSamplerYcbcrConversionFeatures>()
      .setSamplerYcbcrConversion(m_capabilities->GetFeatures().samplerYcbcrConversion);

  m_device = std::make_unique<vk::raii::Device>(*m_physicalDevice,
                                                deviceCreateInfo.get<vk::DeviceCreateInfo>());

  m_graphicsQueue =
      std::make_unique<vk::raii::Queue>(m_device->getQueue(m_graphicsQueueFamilyIndex, 0));
  m_presentQueue =
      std::make_unique<vk::raii::Queue>(m_device->getQueue(m_presentQueueFamilyIndex, 0));
  if (m_queueFamilyProperties[m_graphicsQueueFamilyIndex].queueCount > 1)
  {
    m_coreQueueIndex = 1;
    m_coreQueue =
        std::make_unique<vk::raii::Queue>(m_device->getQueue(m_graphicsQueueFamilyIndex, 1));
  }

  LoadPipelineCache();
}

void CVulkanDevice::LoadPipelineCache()
{
  // the driver ignores data that is not from this device and driver version
  std::vector<uint8_t> data;
  if (XFILE::CFile file; file.LoadFile(std::string(PIPELINE_CACHE_PATH), data) < 0)
    data.clear();

  vk::PipelineCacheCreateInfo createInfo;
  createInfo.setInitialDataSize(data.size()).setPInitialData(data.empty() ? nullptr : data.data());
  m_pipelineCache = std::make_unique<vk::raii::PipelineCache>(*m_device, createInfo);
}

void CVulkanDevice::SavePipelineCache()
{
  if (!m_pipelineCache)
    return;

  try
  {
    const std::vector<uint8_t> data = m_pipelineCache->getData();

    const std::string path{PIPELINE_CACHE_PATH};
    XFILE::CDirectory::Create(URIUtils::GetDirectory(path));
    if (XFILE::CFile file; file.OpenForWrite(path, true))
      file.Write(data.data(), data.size());
  }
  catch (const vk::SystemError& err)
  {
    CLog::LogF(LOGWARNING, "the pipeline cache is not saved: {}", err.what());
  }
}

std::optional<vk::SurfaceFormatKHR> CVulkanDevice::ChooseSurfaceFormat(
    const std::vector<vk::SurfaceFormatKHR>& available)
{
  const auto format =
      std::ranges::find_if(available,
                           [](const vk::SurfaceFormatKHR& candidate)
                           {
                             return candidate.format == vk::Format::eB8G8R8A8Unorm &&
                                    candidate.colorSpace == vk::ColorSpaceKHR::eSrgbNonlinear;
                           });

  if (format == available.end())
    return std::nullopt;

  return *format;
}

void CVulkanDevice::CreateSwapChain(const vk::raii::SurfaceKHR& surface, const vk::Extent2D& extent)
{
  const auto format = ChooseSurfaceFormat(m_physicalDevice->getSurfaceFormatsKHR(*surface));
  if (!format)
    throw std::runtime_error("no format available");

  m_surfaceFormat.format = format->format;
  m_surfaceFormat.colorSpace = format->colorSpace;
  const vk::SurfaceCapabilitiesKHR surfaceCapabilities =
      m_physicalDevice->getSurfaceCapabilitiesKHR(*surface);

  vk::SharingMode sharingMode{vk::SharingMode::eExclusive};
  std::vector<uint32_t> queueFamilyIndices{m_graphicsQueueFamilyIndex, m_presentQueueFamilyIndex};

  if (m_graphicsQueueFamilyIndex != m_presentQueueFamilyIndex)
  {
    sharingMode = vk::SharingMode::eConcurrent;
  }

  // Kodi paces its own frames. Mailbox never blocks the acquire, the always supported FIFO
  // can stall it on compositors that do not release buffers while the surface is idle.
  const auto presentModes = m_physicalDevice->getSurfacePresentModesKHR(*surface);
  const vk::PresentModeKHR presentMode =
      std::ranges::find(presentModes, vk::PresentModeKHR::eMailbox) != presentModes.end()
          ? vk::PresentModeKHR::eMailbox
          : vk::PresentModeKHR::eFifo;

  vk::ImageUsageFlags imageUsage{vk::ImageUsageFlagBits::eColorAttachment};
  m_canReadFrame = static_cast<bool>(surfaceCapabilities.supportedUsageFlags &
                                     vk::ImageUsageFlagBits::eTransferSrc);
  if (m_canReadFrame)
    imageUsage |= vk::ImageUsageFlagBits::eTransferSrc;

  vk::SwapchainCreateInfoKHR swapChainCreateInfo;
  swapChainCreateInfo.setSurface(*surface)
      .setMinImageCount(m_imageCount != 0 ? m_imageCount : surfaceCapabilities.minImageCount)
      .setImageFormat(m_surfaceFormat.format)
      .setImageColorSpace(m_surfaceFormat.colorSpace)
      .setImageExtent(extent)
      .setImageArrayLayers(1)
      .setImageUsage(imageUsage)
      .setImageSharingMode(sharingMode)
      .setQueueFamilyIndices(queueFamilyIndices)
      .setPreTransform(surfaceCapabilities.currentTransform)
      .setCompositeAlpha(vk::CompositeAlphaFlagBitsKHR::eOpaque)
      .setPresentMode(presentMode)
      .setClipped(true);

  if (m_swapChain)
    swapChainCreateInfo.setOldSwapchain(*(*m_swapChain));

  m_swapChain = std::make_unique<vk::raii::SwapchainKHR>(*m_device, swapChainCreateInfo);

  m_images = m_swapChain->getImages();

  // the image count of the first swapchain is asked for again
  if (m_imageCount != 0 && m_images.size() != m_imageCount)
    CLog::Log(LOGWARNING, "[VULKAN] the swapchain has {} images instead of {}", m_images.size(),
              m_imageCount);
  m_imageCount = static_cast<uint32_t>(m_images.size());
  m_swapchainOutOfDate = false;

  m_imageViews.clear();
  m_imageViews.reserve(m_images.size());

  vk::ComponentMapping componentMapping;
  componentMapping.setR(vk::ComponentSwizzle::eR)
      .setG(vk::ComponentSwizzle::eG)
      .setB(vk::ComponentSwizzle::eB)
      .setA(vk::ComponentSwizzle::eA);

  vk::ImageSubresourceRange subResourceRange;
  subResourceRange.setAspectMask(vk::ImageAspectFlagBits::eColor)
      .setBaseMipLevel(0)
      .setLevelCount(1)
      .setBaseArrayLayer(0)
      .setLayerCount(1);

  for (auto image : m_images)
  {
    vk::ImageViewCreateInfo imageViewCreateInfo;
    imageViewCreateInfo.setImage(image)
        .setViewType(vk::ImageViewType::e2D)
        .setFormat(m_surfaceFormat.format)
        .setComponents(componentMapping)
        .setSubresourceRange(subResourceRange);

    m_imageViews.emplace_back(m_device->createImageView(imageViewCreateInfo));
  }

  m_extent = extent;
  m_projection = glm::orthoLH(0.0f, extent.width - 1.0f, 0.0f, extent.height - 1.0f, -1.0f, 1.0f);
  SetViewport(CRect(0, 0, extent.width, extent.height));
}

void CVulkanDevice::SetViewport(const CRect& rect)
{
  m_viewport = vk::Viewport(rect.x1, rect.y1, rect.Width(), rect.Height(), 0.0f, 1.0f);

  // the viewport also limits drawing, as it does with OpenGL
  SetScissor(rect);
}

void CVulkanDevice::GetViewport(CRect& rect) const
{
  rect = CRect(m_viewport.x, m_viewport.y, m_viewport.x + m_viewport.width,
               m_viewport.y + m_viewport.height);
}

void CVulkanDevice::SetScissor(const CRect& rect)
{
  // a scissor outside of the framebuffer is invalid
  const int x1 = std::clamp(MathUtils::round_int(static_cast<double>(rect.x1)), 0,
                            static_cast<int>(m_extent.width));
  const int y1 = std::clamp(MathUtils::round_int(static_cast<double>(rect.y1)), 0,
                            static_cast<int>(m_extent.height));
  const int x2 = std::clamp(MathUtils::round_int(static_cast<double>(rect.x2)), x1,
                            static_cast<int>(m_extent.width));
  const int y2 = std::clamp(MathUtils::round_int(static_cast<double>(rect.y2)), y1,
                            static_cast<int>(m_extent.height));

  m_scissor =
      vk::Rect2D({x1, y1}, {static_cast<uint32_t>(x2 - x1), static_cast<uint32_t>(y2 - y1)});
}

void CVulkanDevice::ResetScissor()
{
  SetScissor(CRect(0, 0, m_extent.width, m_extent.height));
}

void CVulkanDevice::CreateSyncObjects()
{
  // a semaphore that was waited on by a failed present cannot be reused
  m_imageAvailableSemaphores.clear();
  m_renderFinishedSemaphores.clear();
  m_imagesInFlightFences.clear();
  m_imageAcquired = false;
  m_frameSubmitted = false;

  vk::FenceCreateInfo fenceCreateInfo{vk::FenceCreateFlagBits::eSignaled};

  for (auto& fence : m_inFlightFences)
  {
    m_imageAvailableSemaphores.emplace_back(m_device->createSemaphore(vk::SemaphoreCreateInfo()));
    fence = std::make_unique<vk::raii::Fence>(m_device->createFence(fenceCreateInfo));
  }

  // the presentation of an image waits for it, so there is one for every image
  for (size_t i = 0; i < m_images.size(); i++)
    m_renderFinishedSemaphores.emplace_back(m_device->createSemaphore(vk::SemaphoreCreateInfo()));
}

void CVulkanDevice::CreateCommandPool()
{
  if (!m_commandPool)
    m_commandPool = CreateUniqueCommandPool();

  if (!m_resources)
    m_resources = std::make_unique<CVulkanResources>(*this);
}

std::unique_ptr<vk::raii::CommandPool> CVulkanDevice::CreateUniqueCommandPool()
{
  vk::CommandPoolCreateInfo commandPoolCreateInfo;
  commandPoolCreateInfo.setFlags(vk::CommandPoolCreateFlagBits::eResetCommandBuffer)
      .setQueueFamilyIndex(m_graphicsQueueFamilyIndex);

  return std::make_unique<vk::raii::CommandPool>(*m_device, commandPoolCreateInfo);
}

void CVulkanDevice::BeginOffscreenPass(const CVulkanRenderTarget& target, uint32_t framebufferIndex)
{
  m_savedState = {m_viewport, m_scissor, m_projection};

  const vk::Extent2D& extent = target.GetExtent();
  m_viewport = vk::Viewport(0.0f, 0.0f, static_cast<float>(extent.width),
                            static_cast<float>(extent.height), 0.0f, 1.0f);
  m_scissor = vk::Rect2D({0, 0}, extent);

  m_offscreenPasses.push_back({&target, framebufferIndex, {}});
  m_activeOffscreenPass = m_offscreenPasses.size() - 1;
}

void CVulkanDevice::EndOffscreenPass()
{
  m_activeOffscreenPass.reset();
  m_viewport = m_savedState.viewport;
  m_scissor = m_savedState.scissor;
  m_projection = m_savedState.projection;
}

void CVulkanDevice::RemoveFrameCommandBuffer(vk::CommandBuffer commandBuffer)
{
  for (auto& pass : m_passes)
    std::erase(pass.buffers, commandBuffer);
}

void CVulkanDevice::CreateRenderTarget()
{
  vk::Format stencilFormat = vk::Format::eUndefined;
  for (const auto candidate :
       {vk::Format::eS8Uint, vk::Format::eD24UnormS8Uint, vk::Format::eD32SfloatS8Uint})
  {
    if (m_physicalDevice->getFormatProperties(candidate).optimalTilingFeatures &
        vk::FormatFeatureFlagBits::eDepthStencilAttachment)
    {
      stencilFormat = candidate;
      break;
    }
  }
  if (stencilFormat == vk::Format::eUndefined)
    throw std::runtime_error("no stencil format available");

  vk::ImageAspectFlags aspect = vk::ImageAspectFlagBits::eStencil;
  if (stencilFormat != vk::Format::eS8Uint)
    aspect |= vk::ImageAspectFlagBits::eDepth;

  std::vector<vk::ImageView> views;
  std::vector<vk::ImageView> stencilViews;
  m_stencilAttachments.clear();
  for (const auto& view : m_imageViews)
  {
    views.emplace_back(*view);

    StencilAttachment& attachment = m_stencilAttachments.emplace_back();
    std::tie(attachment.image, attachment.memory) = m_resources->CreateImage(
        m_extent, stencilFormat, vk::ImageTiling::eOptimal,
        vk::ImageUsageFlagBits::eDepthStencilAttachment, vk::MemoryPropertyFlagBits::eDeviceLocal);

    vk::ImageViewCreateInfo viewCreateInfo;
    viewCreateInfo.setImage(**attachment.image)
        .setViewType(vk::ImageViewType::e2D)
        .setFormat(stencilFormat)
        .setSubresourceRange(vk::ImageSubresourceRange(aspect, 0, 1, 0, 1));
    attachment.view = MakeUnique<vk::raii::ImageView>(*m_device, viewCreateInfo);
    stencilViews.emplace_back(**attachment.view);
  }

  m_renderTarget = std::make_unique<CVulkanRenderTarget>(
      *m_device, m_surfaceFormat.format, m_extent, views, stencilFormat, stencilViews,
      vk::ImageLayout::ePresentSrcKHR);
  ResetFramePasses();
}

void CVulkanDevice::ResetFramePasses()
{
  m_frameBarriers.clear();
  m_passes.clear();
  m_offscreenPasses.clear();
  m_activeOffscreenPass.reset();
  m_frameRead = false;
  m_passes.push_back({m_renderTarget.get(), m_imageIndex, {}});
}

bool CVulkanDevice::Begin()
{
  // the GUI still has to run its frames, so that animations and window changes complete
  if (m_deviceLost)
  {
    auto& frame = CurrentFrameResources();
    frame.secondaryCommandBuffersUsed = 0;
    frame.vertexOffset = 0;
    // nothing runs on the GPU any more and the frame number no longer advances
    ReleaseRetired(ReleaseMode::All);
    return true;
  }

  try
  {
    return BeginFrame();
  }
  catch (const vk::DeviceLostError& err)
  {
    OnDeviceLost(err);
    return false;
  }
}

bool CVulkanDevice::BeginFrame()
{
  // A frame that drew nothing is not presented, so its image is still held
  if (m_imageAcquired)
    return true;

  vk::Result res = m_device->waitForFences(**m_inFlightFences[m_currentFrame], VK_TRUE,
                                           std::numeric_limits<uint64_t>::max());
  if (res != vk::Result::eSuccess)
    throw std::runtime_error("waitForFences failed");

  ReleaseRetired(ReleaseMode::FramesDone);

  auto& frame = CurrentFrameResources();
  frame.secondaryCommandBuffersUsed = 0;
  frame.vertexOffset = 0;

  try
  {
    auto [result, index] =
        m_swapChain->acquireNextImage(1000000000, *m_imageAvailableSemaphores[m_currentFrame]);

    // a timeout is not an error but acquired nothing, the semaphore will not be signaled
    if (result != vk::Result::eSuccess && result != vk::Result::eSuboptimalKHR)
    {
      CLog::LogF(LOGWARNING, "acquiring a swapchain image failed: {}", vk::to_string(result));
      return false;
    }

    m_imageIndex = index;
    m_passes.front().framebufferIndex = index;
    m_imageAcquired = true;
  }
  catch (const vk::OutOfDateKHRError&)
  {
    m_swapchainOutOfDate = true;
    return false;
  }

  return true;
}

void CVulkanDevice::End()
{
  if (m_deviceLost)
  {
    ResetFramePasses();
    return;
  }

  try
  {
    EndFrame();
  }
  catch (const vk::DeviceLostError& err)
  {
    OnDeviceLost(err);
  }
}

void CVulkanDevice::EndFrame()
{
  // Nothing can be drawn to an image that was not acquired
  if (!m_imageAcquired)
  {
    ResetFramePasses();
    return;
  }

  // Nothing was drawn: the image is in an undefined layout and cannot be presented
  if (!HasFrameCommands())
    return;

  WaitForImage();
  m_imagesInFlightFences[m_imageIndex] = &*m_inFlightFences[m_currentFrame];

  RecordFrameCommandBuffer();

  vk::PipelineStageFlags pipelineStageFlags(vk::PipelineStageFlagBits::eColorAttachmentOutput);

  vk::SubmitInfo submitInfo;
  submitInfo.setCommandBuffers(*m_frameCommandBuffers[m_imageIndex])
      .setSignalSemaphores(*m_renderFinishedSemaphores[m_imageIndex]);
  if (!m_frameRead)
    submitInfo.setWaitSemaphores(*m_imageAvailableSemaphores[m_currentFrame])
        .setWaitDstStageMask(pipelineStageFlags);

  m_device->resetFences(**m_inFlightFences[m_currentFrame]);

  SubmitGraphics(submitInfo, **m_inFlightFences[m_currentFrame]);
  m_imageAcquired = false;
  m_frameSubmitted = true;
}

void CVulkanDevice::WaitForImage()
{
  auto it = m_imagesInFlightFences.find(m_imageIndex);
  if (it != m_imagesInFlightFences.end())
  {
    vk::Result res = m_device->waitForFences(**m_imagesInFlightFences[m_imageIndex], VK_TRUE,
                                             std::numeric_limits<uint64_t>::max());

    if (res != vk::Result::eSuccess)
      throw std::runtime_error("waitForFences failed");
  }
}

std::unique_ptr<uint8_t[]> CVulkanDevice::ReadFrame(const vk::Rect2D& region)
{
  if (m_deviceLost || !m_canReadFrame || !m_imageAcquired)
    return nullptr;

  // the image is undefined until something is drawn to it
  if (!m_frameRead &&
      std::ranges::all_of(m_passes, [](const FramePass& pass) { return pass.buffers.empty(); }))
    return nullptr;

  try
  {
    return SubmitAndReadFrame(region);
  }
  catch (const vk::DeviceLostError& err)
  {
    OnDeviceLost(err);
  }
  catch (const vk::SystemError& err)
  {
    CLog::LogF(LOGERROR, "the frame is not read: {}", err.what());
  }
  return nullptr;
}

std::unique_ptr<uint8_t[]> CVulkanDevice::SubmitAndReadFrame(const vk::Rect2D& region)
{
  const vk::DeviceSize size = vk::DeviceSize{4} * region.extent.width * region.extent.height;

  // reading memory that is not cached is slow, but a device doesn't have to have any that is
  vk::MemoryPropertyFlags properties =
      vk::MemoryPropertyFlagBits::eHostVisible | vk::MemoryPropertyFlagBits::eHostCoherent;
  const vk::MemoryPropertyFlags cached = properties | vk::MemoryPropertyFlagBits::eHostCached;
  const auto memoryProperties = m_physicalDevice->getMemoryProperties();
  if (std::ranges::any_of(memoryProperties.memoryTypes, [&cached](const vk::MemoryType& type)
                          { return (type.propertyFlags & cached) == cached; }))
    properties = cached;

  const auto [buffer, memory] =
      m_resources->CreateBuffer(size, vk::BufferUsageFlagBits::eTransferDst, properties);

  WaitForImage();

  vk::CommandBufferAllocateInfo allocateInfo;
  allocateInfo.setCommandPool(**m_commandPool)
      .setLevel(vk::CommandBufferLevel::ePrimary)
      .setCommandBufferCount(1);
  const auto commandBuffers = m_device->allocateCommandBuffers(allocateInfo);
  const auto& commandBuffer = commandBuffers.front();

  commandBuffer.begin(vk::CommandBufferBeginInfo(vk::CommandBufferUsageFlagBits::eOneTimeSubmit));
  RecordFramePasses(commandBuffer);

  vk::ImageMemoryBarrier barrier;
  barrier.setSrcAccessMask(vk::AccessFlagBits::eColorAttachmentWrite)
      .setDstAccessMask(vk::AccessFlagBits::eTransferRead)
      .setOldLayout(vk::ImageLayout::ePresentSrcKHR)
      .setNewLayout(vk::ImageLayout::eTransferSrcOptimal)
      .setSrcQueueFamilyIndex(VK_QUEUE_FAMILY_IGNORED)
      .setDstQueueFamilyIndex(VK_QUEUE_FAMILY_IGNORED)
      .setImage(m_images[m_imageIndex])
      .setSubresourceRange({vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1});
  commandBuffer.pipelineBarrier(vk::PipelineStageFlagBits::eColorAttachmentOutput |
                                    vk::PipelineStageFlagBits::eTransfer,
                                vk::PipelineStageFlagBits::eTransfer, {}, {}, {}, barrier);

  vk::BufferImageCopy copy;
  copy.setImageSubresource({vk::ImageAspectFlagBits::eColor, 0, 0, 1})
      .setImageOffset({region.offset.x, region.offset.y, 0})
      .setImageExtent(vk::Extent3D(region.extent, 1));
  commandBuffer.copyImageToBuffer(m_images[m_imageIndex], vk::ImageLayout::eTransferSrcOptimal,
                                  **buffer, copy);

  barrier.setSrcAccessMask({})
      .setDstAccessMask({})
      .setOldLayout(vk::ImageLayout::eTransferSrcOptimal)
      .setNewLayout(vk::ImageLayout::ePresentSrcKHR);
  const vk::BufferMemoryBarrier hostBarrier(vk::AccessFlagBits::eTransferWrite,
                                            vk::AccessFlagBits::eHostRead, VK_QUEUE_FAMILY_IGNORED,
                                            VK_QUEUE_FAMILY_IGNORED, **buffer, 0, VK_WHOLE_SIZE);
  commandBuffer.pipelineBarrier(vk::PipelineStageFlagBits::eTransfer,
                                vk::PipelineStageFlagBits::eColorAttachmentOutput |
                                    vk::PipelineStageFlagBits::eHost,
                                {}, {}, hostBarrier, barrier);
  commandBuffer.end();

  const vk::PipelineStageFlags waitStage(vk::PipelineStageFlagBits::eColorAttachmentOutput);
  vk::SubmitInfo submitInfo;
  submitInfo.setCommandBuffers(*commandBuffer);
  if (!m_frameRead)
    submitInfo.setWaitSemaphores(*m_imageAvailableSemaphores[m_currentFrame])
        .setWaitDstStageMask(waitStage);

  const vk::raii::Fence fence = m_device->createFence({});
  SubmitGraphics(submitInfo, *fence);

  // the rest of the frame is drawn on top of what was submitted
  ResetFramePasses();
  m_passes.front().load = true;
  m_frameRead = true;

  if (m_device->waitForFences(*fence, VK_TRUE, std::numeric_limits<uint64_t>::max()) !=
      vk::Result::eSuccess)
    throw std::runtime_error("waitForFences failed");

  auto pixels = std::make_unique_for_overwrite<uint8_t[]>(size);
  std::memcpy(pixels.get(), memory->mapMemory(0, size), size);
  memory->unmapMemory();
  return pixels;
}

void CVulkanDevice::RecordFrameCommandBuffer()
{
  // the swapchain can come back with another number of images
  if (m_frameCommandBuffers.size() != m_images.size())
  {
    vk::CommandBufferAllocateInfo commandBufferAllocateInfo;
    commandBufferAllocateInfo.setCommandPool(*(*m_commandPool))
        .setLevel(vk::CommandBufferLevel::ePrimary)
        .setCommandBufferCount(m_images.size());

    m_frameCommandBuffers = m_device->allocateCommandBuffers(commandBufferAllocateInfo);
  }

  auto& commandBuffer = m_frameCommandBuffers[m_imageIndex];
  commandBuffer.begin(vk::CommandBufferBeginInfo(vk::CommandBufferUsageFlagBits::eOneTimeSubmit));
  RecordFramePasses(commandBuffer);
  commandBuffer.end();
}

void CVulkanDevice::RecordFramePasses(const vk::raii::CommandBuffer& commandBuffer)
{
  if (!m_frameBarriers.empty())
  {
    commandBuffer.pipelineBarrier(vk::PipelineStageFlagBits::eTopOfPipe,
                                  vk::PipelineStageFlagBits::eFragmentShader, {}, {}, {},
                                  m_frameBarriers);
  }

  const std::array<vk::ClearValue, 2> clearValues{};
  std::vector<const FramePass*> passes;
  for (const auto& pass : m_offscreenPasses)
    passes.emplace_back(&pass);
  for (const auto& pass : m_passes)
    passes.emplace_back(&pass);

  for (const FramePass* passPtr : passes)
  {
    const FramePass& pass = *passPtr;
    if (pass.buffers.empty())
      continue;

    vk::RenderPassBeginInfo renderPassBeginInfo(
        pass.load ? *pass.target->GetLoadRenderPass() : *pass.target->GetRenderPass(),
        *pass.target->GetFramebuffer(pass.framebufferIndex),
        vk::Rect2D({0, 0}, pass.target->GetExtent()), clearValues);

    // all draws of a pass are recorded as secondary buffers, so that it is a single render pass
    commandBuffer.beginRenderPass(renderPassBeginInfo,
                                  vk::SubpassContents::eSecondaryCommandBuffers);
    commandBuffer.executeCommands(pass.buffers);
    commandBuffer.endRenderPass();
  }
}

bool CVulkanDevice::Present()
{
  if (m_deviceLost)
    return false;

  try
  {
    return PresentFrame();
  }
  catch (const vk::DeviceLostError& err)
  {
    OnDeviceLost(err);
    return false;
  }
}

bool CVulkanDevice::PresentFrame()
{
  if (!m_frameSubmitted)
    return false;

  m_frameSubmitted = false;

  vk::PresentInfoKHR presentInfo;
  presentInfo.setWaitSemaphores(*m_renderFinishedSemaphores[m_imageIndex])
      .setSwapchains(*(*m_swapChain))
      .setImageIndices(m_imageIndex);

  try
  {
    // suboptimal still shows the frame, recreating would not change it
    std::lock_guard lock(m_queueMutex);
    std::ignore = m_presentQueue->presentKHR(presentInfo);
  }
  catch (const vk::OutOfDateKHRError&)
  {
    m_swapchainOutOfDate = true;
  }

  m_currentFrame = (m_currentFrame + 1) % FRAMES_IN_FLIGHT;

  ResetFramePasses();
  m_frameNumber++;

  return true;
}

bool CVulkanDevice::AllocateFrameVertices(const std::vector<Vertex>& vertices,
                                          vk::Buffer& buffer,
                                          vk::DeviceSize& offset)
{
  constexpr vk::DeviceSize frameVertexBufferSize = 8 * 1024 * 1024;

  auto& frame = CurrentFrameResources();

  if (!frame.vertexBuffer)
  {
    std::tie(frame.vertexBuffer, frame.vertexMemory) = m_resources->CreateBuffer(
        frameVertexBufferSize, vk::BufferUsageFlagBits::eVertexBuffer,
        vk::MemoryPropertyFlagBits::eHostVisible | vk::MemoryPropertyFlagBits::eHostCoherent);
    frame.vertexData =
        static_cast<uint8_t*>(frame.vertexMemory->mapMemory(0, frameVertexBufferSize));
  }

  const vk::DeviceSize size = sizeof(Vertex) * vertices.size();
  if (frame.vertexOffset + size > frameVertexBufferSize)
    return false;

  std::ranges::copy(vertices, reinterpret_cast<Vertex*>(frame.vertexData + frame.vertexOffset));

  buffer = **frame.vertexBuffer;
  offset = frame.vertexOffset;
  frame.vertexOffset += size;

  return true;
}

vk::raii::CommandBuffer& CVulkanDevice::AcquireFrameCommandBuffer()
{
  auto& frame = CurrentFrameResources();

  if (frame.secondaryCommandBuffersUsed == frame.secondaryCommandBuffers.size())
  {
    vk::CommandBufferAllocateInfo commandBufferAllocateInfo;
    commandBufferAllocateInfo.setCommandPool(*(*m_commandPool))
        .setLevel(vk::CommandBufferLevel::eSecondary)
        .setCommandBufferCount(1);

    auto buffers = m_device->allocateCommandBuffers(commandBufferAllocateInfo);
    frame.secondaryCommandBuffers.emplace_back(std::move(buffers.front()));
  }

  return frame.secondaryCommandBuffers[frame.secondaryCommandBuffersUsed++];
}

void CVulkanDevice::ClearColor(const std::array<float, 4>& color)
{
  if (!m_imageAcquired)
    return;

  auto& commandBuffer = AcquireFrameCommandBuffer();

  const auto& target = GetRenderTarget();
  vk::CommandBufferInheritanceInfo inheritanceInfo(*target.GetRenderPass(), 0,
                                                   *target.GetFramebuffer(GetFramebufferIndex()));
  commandBuffer.begin(
      vk::CommandBufferBeginInfo(vk::CommandBufferUsageFlagBits::eRenderPassContinue |
                                     vk::CommandBufferUsageFlagBits::eOneTimeSubmit,
                                 &inheritanceInfo));

  const vk::ClearAttachment attachment(vk::ImageAspectFlagBits::eColor, 0,
                                       vk::ClearValue(vk::ClearColorValue(color)));
  const vk::ClearRect rect(m_scissor, 0, 1);
  commandBuffer.clearAttachments(attachment, rect);
  commandBuffer.end();

  AddFrameCommandBuffer(commandBuffer);
}

bool CVulkanDevice::AcceptsDeviceCreateInfo(const vk::DeviceCreateInfo& createInfo)
{
  bool accepted = true;

  for (const char* name :
       std::span(createInfo.ppEnabledExtensionNames, createInfo.enabledExtensionCount))
  {
    if (!m_capabilities->IsEnabled(name))
    {
      CLog::LogF(LOGERROR, "The device lacks the extension {}", name);
      accepted = false;
    }
  }

  if (createInfo.pEnabledFeatures)
  {
    // the features are all VkBool32, in the order of the structure
    static_assert(sizeof(vk::PhysicalDeviceFeatures) % sizeof(VkBool32) == 0);
    constexpr size_t count = sizeof(vk::PhysicalDeviceFeatures) / sizeof(VkBool32);
    const auto* wanted = reinterpret_cast<const VkBool32*>(createInfo.pEnabledFeatures);
    const auto* have = reinterpret_cast<const VkBool32*>(&m_enabledFeatures);
    for (size_t i = 0; i < count; i++)
    {
      if (wanted[i] && !have[i])
      {
        CLog::LogF(LOGERROR, "The device lacks the feature number {}", i);
        accepted = false;
      }
    }
  }

  for (const auto& queue : std::span(createInfo.pQueueCreateInfos, createInfo.queueCreateInfoCount))
  {
    const uint32_t available = queue.queueFamilyIndex < m_createdQueueCounts.size()
                                   ? m_createdQueueCounts[queue.queueFamilyIndex]
                                   : 0;
    if (queue.queueCount > available)
    {
      CLog::LogF(LOGERROR, "The device lacks {} queues in the family {}", queue.queueCount,
                 queue.queueFamilyIndex);
      accepted = false;
    }
  }

  // it runs on the device now and its queues are the family's, so Kodi's own copy goes on the
  // graphics queue that the core is told to lock
  if (accepted)
    m_coreSharesGraphicsQueue = true;
  return accepted;
}

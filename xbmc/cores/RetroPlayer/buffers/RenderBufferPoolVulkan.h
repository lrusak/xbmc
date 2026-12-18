/*
 *  Copyright (C) 2026 Team Kodi
 *  This file is part of Kodi - https://kodi.tv
 *
 *  SPDX-License-Identifier: GPL-2.0-or-later
 *  See LICENSES/README.md for more information.
 */

#pragma once

#include "BaseRenderBufferPool.h"

#include <array>
#include <memory>
#include <mutex>
#include <optional>
#include <vector>

#include <vulkan/vulkan_raii.hpp>

namespace KODI
{
namespace RENDERING::VULKAN
{
class CVulkanDevice;
}

namespace RETRO
{
struct VulkanCaptureSync;

//! \brief An image a core renders into, handed over the way libretro's set_image does
struct VulkanClientImage
{
  vk::Image image;
  //! Sampled to take the frame
  vk::ImageView view;
  //! The layout the core left the image in, shader read or general
  vk::ImageLayout layout{vk::ImageLayout::eShaderReadOnlyOptimal};
  //! Waited for, once, by the copy that takes the frame
  std::vector<vk::Semaphore> semaphores;
};

/*!
 * \brief Frames for game clients that render with Vulkan themselves
 *
 * The client submits on the queue it is given, and hands a finished image over with
 * SetImage(). The pool copies it into an image of its own, on the client's thread, so that
 * the renderers only ever sample images the client has no access to.
 *
 * Everything except the renderer's wait on a capture is for the client's thread.
 */
class CRenderBufferPoolVulkan : public CBaseRenderBufferPool
{
public:
  CRenderBufferPoolVulkan() = default;
  ~CRenderBufferPoolVulkan() override;

  // Implementation of IRenderBufferPool via CBaseRenderBufferPool
  bool IsCompatible(const CRenderVideoSettings& renderSettings) const override;
  IRenderBuffer* GetBuffer(unsigned int width, unsigned int height) override;
  void Return(IRenderBuffer* buffer) override;

  bool SupportsHardwareRendering() const override;
  bool CreateContext(const HwContextProperties& properties) override;
  IRenderBuffer* CaptureClientFrame(IRenderBuffer* clientBuffer,
                                    unsigned int width,
                                    unsigned int height) override;
  void DestroyContext() override;

  //! \brief The handles a libretro Vulkan core is given
  struct DeviceInfo
  {
    VkInstance instance{};
    VkPhysicalDevice physicalDevice{};
    VkDevice device{};
    VkQueue queue{};
    uint32_t queueFamily{0};
    uint32_t queueIndex{0};
    PFN_vkGetInstanceProcAddr getInstanceProcAddr{};
    PFN_vkGetDeviceProcAddr getDeviceProcAddr{};
  };
  bool GetDeviceInfo(DeviceInfo& info) const;
  //! \brief Whether Kodi's device can be used where the client wanted its own created
  bool AdoptDevice(const VkDeviceCreateInfo& createInfo);

  // The functions of libretro's render interface
  void LockQueue();
  void UnlockQueue();
  uint32_t GetSyncIndex() const;
  uint32_t GetSyncIndexMask() const;
  //! \brief Wait until the frame taken at the current sync index has been copied
  void WaitSyncIndex();
  void SetImage(VulkanClientImage image);
  //! \brief Submitted in front of the next copy
  void SetCommandBuffers(std::vector<vk::CommandBuffer> commandBuffers);
  //! \brief Signaled by the next copy
  void SetSignalSemaphore(vk::Semaphore semaphore);

protected:
  // Implementation of CBaseRenderBufferPool
  IRenderBuffer* CreateRenderBuffer(void* header = nullptr) override { return nullptr; }
  bool ConfigureInternal() override;

private:
  static constexpr uint32_t SYNC_INDICES = 3;

  RENDERING::VULKAN::CVulkanDevice* m_device{nullptr};
  std::shared_ptr<vk::raii::CommandPool> m_commandPool;
  std::shared_ptr<std::mutex> m_commandPoolMutex;

  std::mutex m_mutex;
  std::optional<VulkanClientImage> m_pending;
  std::vector<vk::CommandBuffer> m_commandBuffers;
  vk::Semaphore m_signalSemaphore;
  uint32_t m_syncIndex{0};
  std::array<std::shared_ptr<VulkanCaptureSync>, SYNC_INDICES> m_slots;

  // What draws the client's image into the capture
  bool CreateCaptureResources();
  vk::raii::Sampler m_sampler{nullptr};
  vk::raii::DescriptorSetLayout m_descriptorLayout{nullptr};
  vk::raii::PipelineLayout m_pipelineLayout{nullptr};
  vk::raii::RenderPass m_renderPass{nullptr};
  vk::raii::Pipeline m_pipeline{nullptr};
};
} // namespace RETRO
} // namespace KODI

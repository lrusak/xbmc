/*
 *  Copyright (C) 2026 Team Kodi
 *  This file is part of Kodi - https://kodi.tv
 *
 *  SPDX-License-Identifier: GPL-2.0-or-later
 *  See LICENSES/README.md for more information.
 */

// Prototype check of the pool without a game: a thread plays a libretro Vulkan core, rendering
// colours into images of its own on the queue it is given and handing them over, while Kodi
// draws. Started by KODI_VULKAN_CORE_SELFTEST=1.

#include "RenderBufferPoolVulkanSelfTest.h"

#include "RenderBufferPoolVulkan.h"
#include "RenderBufferVulkan.h"
#include "guilib/TextureVulkan.h"
#include "utils/log.h"

#include <array>
#include <chrono>
#include <cstdlib>
#include <thread>
#include <vector>

using namespace KODI;
using namespace RETRO;

namespace
{
constexpr uint32_t W = 64;
constexpr uint32_t H = 64;
constexpr int FRAMES = 300;

uint32_t FindMemory(VkPhysicalDevice gpu, uint32_t bits, VkMemoryPropertyFlags flags)
{
  VkPhysicalDeviceMemoryProperties props;
  vkGetPhysicalDeviceMemoryProperties(gpu, &props);
  for (uint32_t i = 0; i < props.memoryTypeCount; i++)
  {
    if ((bits & (1u << i)) && (props.memoryTypes[i].propertyFlags & flags) == flags)
      return i;
  }
  return 0;
}

void Barrier(VkCommandBuffer cmd,
             VkImage image,
             VkImageLayout from,
             VkImageLayout to,
             VkAccessFlags srcAccess,
             VkPipelineStageFlags srcStage,
             VkAccessFlags dstAccess,
             VkPipelineStageFlags dstStage)
{
  VkImageMemoryBarrier barrier{};
  barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
  barrier.srcAccessMask = srcAccess;
  barrier.dstAccessMask = dstAccess;
  barrier.oldLayout = from;
  barrier.newLayout = to;
  barrier.srcQueueFamilyIndex = barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
  barrier.image = image;
  barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
  vkCmdPipelineBarrier(cmd, srcStage, dstStage, 0, 0, nullptr, 0, nullptr, 1, &barrier);
}
} // namespace

void KODI::RETRO::RunVulkanCoreSelfTest()
{
  // let the GUI start drawing so that the two use the queue at the same time
  std::this_thread::sleep_for(std::chrono::seconds(4));

  auto pool = std::make_shared<CRenderBufferPoolVulkan>();
  CRenderBufferPoolVulkan::DeviceInfo info;
  if (!pool->Configure(AV_PIX_FMT_NONE) || !pool->CreateContext({}) || !pool->GetDeviceInfo(info))
  {
    CLog::Log(LOGERROR, "VULKAN-CORE-SELFTEST: no context");
    return;
  }
  CLog::Log(LOGINFO, "VULKAN-CORE-SELFTEST: queue family {} index {}", info.queueFamily,
            info.queueIndex);

  constexpr uint32_t count = 3;
  std::array<VkImage, count> images{};
  std::array<VkImageView, count> views{};
  std::array<VkDeviceMemory, count> memories{};
  std::array<VkSemaphore, count> semaphores{};
  std::array<VkCommandBuffer, count> cmds{};
  VkCommandPool commandPool;
  VkCommandPoolCreateInfo cpi{};
  cpi.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
  cpi.queueFamilyIndex = info.queueFamily;
  cpi.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
  vkCreateCommandPool(info.device, &cpi, nullptr, &commandPool);
  VkCommandBufferAllocateInfo cai{};
  cai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
  cai.commandPool = commandPool;
  cai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
  cai.commandBufferCount = count;
  vkAllocateCommandBuffers(info.device, &cai, cmds.data());

  for (uint32_t i = 0; i < count; i++)
  {
    VkImageCreateInfo ic{};
    ic.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    ic.imageType = VK_IMAGE_TYPE_2D;
    ic.format = VK_FORMAT_R8G8B8A8_UNORM;
    ic.extent = {W, H, 1};
    ic.mipLevels = ic.arrayLayers = 1;
    ic.samples = VK_SAMPLE_COUNT_1_BIT;
    ic.usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT |
               VK_IMAGE_USAGE_SAMPLED_BIT;
    vkCreateImage(info.device, &ic, nullptr, &images[i]);
    VkMemoryRequirements req;
    vkGetImageMemoryRequirements(info.device, images[i], &req);
    VkMemoryAllocateInfo ma{};
    ma.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    ma.allocationSize = req.size;
    ma.memoryTypeIndex =
        FindMemory(info.physicalDevice, req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    vkAllocateMemory(info.device, &ma, nullptr, &memories[i]);
    vkBindImageMemory(info.device, images[i], memories[i], 0);
    VkImageViewCreateInfo vci{};
    vci.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    vci.image = images[i];
    vci.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vci.format = VK_FORMAT_R8G8B8A8_UNORM;
    vci.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    vkCreateImageView(info.device, &vci, nullptr, &views[i]);
    VkSemaphoreCreateInfo sci{};
    sci.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
    vkCreateSemaphore(info.device, &sci, nullptr, &semaphores[i]);
  }

  VkBuffer readback;
  VkDeviceMemory readbackMemory;
  uint32_t* host;
  VkBufferCreateInfo bci{};
  bci.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
  bci.size = W * H * 4;
  bci.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
  vkCreateBuffer(info.device, &bci, nullptr, &readback);
  VkMemoryRequirements breq;
  vkGetBufferMemoryRequirements(info.device, readback, &breq);
  VkMemoryAllocateInfo bma{};
  bma.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
  bma.allocationSize = breq.size;
  bma.memoryTypeIndex =
      FindMemory(info.physicalDevice, breq.memoryTypeBits,
                 VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
  vkAllocateMemory(info.device, &bma, nullptr, &readbackMemory);
  vkBindBufferMemory(info.device, readback, readbackMemory, 0);
  vkMapMemory(info.device, readbackMemory, 0, VK_WHOLE_SIZE, 0, reinterpret_cast<void**>(&host));
  VkCommandBuffer readCmd;
  cai.commandBufferCount = 1;
  vkAllocateCommandBuffers(info.device, &cai, &readCmd);
  VkFence readFence;
  VkFenceCreateInfo fci{};
  fci.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
  vkCreateFence(info.device, &fci, nullptr, &readFence);

  int checked = 0;
  int wrong = 0;
  for (int frame = 0; frame < FRAMES; frame++)
  {
    pool->WaitSyncIndex();
    const uint32_t index = pool->GetSyncIndex();
    const uint8_t red = static_cast<uint8_t>(frame * 7 + 1);
    const uint8_t green = static_cast<uint8_t>(frame * 13 + 3);

    VkCommandBuffer cmd = cmds[index];
    vkResetCommandBuffer(cmd, 0);
    VkCommandBufferBeginInfo bi{};
    bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    vkBeginCommandBuffer(cmd, &bi);
    Barrier(cmd, images[index], VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0,
            VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_ACCESS_TRANSFER_WRITE_BIT,
            VK_PIPELINE_STAGE_TRANSFER_BIT);
    VkClearColorValue color{};
    color.float32[0] = red / 255.0f;
    color.float32[1] = green / 255.0f;
    color.float32[3] = 1.0f;
    const VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    vkCmdClearColorImage(cmd, images[index], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &color, 1,
                         &range);
    Barrier(cmd, images[index], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_ACCESS_TRANSFER_WRITE_BIT,
            VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_SHADER_READ_BIT,
            VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
    vkEndCommandBuffer(cmd);

    VkSubmitInfo si{};

    si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    si.commandBufferCount = 1;
    si.pCommandBuffers = &cmd;
    si.signalSemaphoreCount = std::getenv("KODI_VULKAN_CORE_SELFTEST_NOSEM") ? 0 : 1;
    si.pSignalSemaphores = &semaphores[index];
    pool->LockQueue();
    vkQueueSubmit(info.queue, 1, &si, VK_NULL_HANDLE);
    pool->UnlockQueue();

    // dropping the semaphore leaves nothing ordering the copy after the render, which the
    // synchronization validation has to report
    const bool noSemaphore = std::getenv("KODI_VULKAN_CORE_SELFTEST_NOSEM") != nullptr;
    pool->SetImage({vk::Image(images[index]), vk::ImageView(views[index]),
                    vk::ImageLayout::eShaderReadOnlyOptimal,
                    noSemaphore ? std::vector<vk::Semaphore>{}
                                : std::vector<vk::Semaphore>{vk::Semaphore(semaphores[index])}});
    IRenderBuffer* buffer = pool->CaptureClientFrame(nullptr, W, H);
    if (!buffer)
    {
      wrong++;
      continue;
    }
    buffer->UploadTexture();

    // read the copy back
    const VkImage copy =
        static_cast<VkImage>(static_cast<CTextureVulkan&>(
                                 *static_cast<CRenderBufferVulkanCapture*>(buffer)->GetTexture())
                                 .GetImage());
    vkResetCommandBuffer(readCmd, 0);
    vkBeginCommandBuffer(readCmd, &bi);
    Barrier(readCmd, copy, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, 0, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
            VK_ACCESS_TRANSFER_READ_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
    VkBufferImageCopy region{};
    region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.imageExtent = {W, H, 1};
    vkCmdCopyImageToBuffer(readCmd, copy, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, readback, 1,
                           &region);
    vkEndCommandBuffer(readCmd);
    VkSubmitInfo rsi{};
    rsi.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    rsi.commandBufferCount = 1;
    rsi.pCommandBuffers = &readCmd;
    pool->LockQueue();
    vkQueueSubmit(info.queue, 1, &rsi, readFence);
    pool->UnlockQueue();
    vkWaitForFences(info.device, 1, &readFence, VK_TRUE, UINT64_MAX);
    vkResetFences(info.device, 1, &readFence);

    const uint32_t expected = 0xFF000000u | (static_cast<uint32_t>(green) << 8) | red;
    checked++;
    if (host[0] != expected || host[W * H - 1] != expected)
      wrong++;
    buffer->Release();
  }

  vkDeviceWaitIdle(info.device);
  CLog::Log(LOGINFO, "VULKAN-CORE-SELFTEST: {} frames copied, {} wrong", checked, wrong);
  pool->DestroyContext();

  vkDestroyFence(info.device, readFence, nullptr);
  vkDestroyBuffer(info.device, readback, nullptr);
  vkFreeMemory(info.device, readbackMemory, nullptr);
  for (uint32_t i = 0; i < count; i++)
  {
    vkDestroyImage(info.device, images[i], nullptr);
    vkFreeMemory(info.device, memories[i], nullptr);
    vkDestroySemaphore(info.device, semaphores[i], nullptr);
  }
  vkDestroyCommandPool(info.device, commandPool, nullptr);
}

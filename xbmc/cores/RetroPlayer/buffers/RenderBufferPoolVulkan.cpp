/*
 *  Copyright (C) 2026 Team Kodi
 *  This file is part of Kodi - https://kodi.tv
 *
 *  SPDX-License-Identifier: GPL-2.0-or-later
 *  See LICENSES/README.md for more information.
 */

#include "RenderBufferPoolVulkan.h"

#include "RenderBufferVulkan.h"
#include "ServiceBroker.h"
#include "cores/RetroPlayer/rendering/RenderVideoSettings.h"
#include "guilib/TextureVulkan.h"
#include "rendering/vulkan/RenderSystemVulkan.h"
#include "utils/log.h"

#include <algorithm>
#include <array>

using namespace KODI;
using namespace RETRO;

namespace
{
RENDERING::VULKAN::CRenderSystemVulkan& GetRenderSystem()
{
  return static_cast<RENDERING::VULKAN::CRenderSystemVulkan&>(*CServiceBroker::GetRenderSystem());
}
} // namespace

CRenderBufferPoolVulkan::~CRenderBufferPoolVulkan() = default;

bool CRenderBufferPoolVulkan::IsCompatible(const CRenderVideoSettings& renderSettings) const
{
  return renderSettings.GetScalingMethod() == SCALINGMETHOD::NEAREST ||
         renderSettings.GetScalingMethod() == SCALINGMETHOD::LINEAR;
}

bool CRenderBufferPoolVulkan::ConfigureInternal()
{
  // Frames the client renders have no pixel format, the software pools take the others
  return m_format == AV_PIX_FMT_NONE;
}

bool CRenderBufferPoolVulkan::SupportsHardwareRendering() const
{
  return true;
}

bool CRenderBufferPoolVulkan::CreateContext(const HwContextProperties& properties)
{
  auto& device = GetRenderSystem().GetDevice();
  try
  {
    m_commandPoolMutex = std::make_shared<std::mutex>();
    m_commandPool = std::make_shared<vk::raii::CommandPool>(
        device.GetDevice(), vk::CommandPoolCreateInfo({}, device.GetGraphicsQueueFamilyIndex()));
    m_device = &device;
    if (!CreateCaptureResources())
      return false;
  }
  catch (const vk::SystemError& err)
  {
    CLog::LogF(LOGERROR, "Creating the command pool failed: {}", err.what());
    return false;
  }

  std::unique_lock lock(m_mutex);
  m_device = &device;
  m_syncIndex = 0;
  return true;
}

void CRenderBufferPoolVulkan::DestroyContext()
{
  // The client's thread is stopped by now, so nothing submits on the queue any more
  std::array<std::shared_ptr<VulkanCaptureSync>, SYNC_INDICES> slots;
  {
    std::unique_lock lock(m_mutex);
    std::ranges::swap_ranges(slots, m_slots);
    m_pending.reset();
    m_commandBuffers.clear();
    m_signalSemaphore = vk::Semaphore{};
    m_device = nullptr;
  }
  for (const auto& slot : slots)
  {
    if (slot)
      slot->Wait();
  }
  m_commandPool.reset();
  m_commandPoolMutex.reset();
  m_pipeline = nullptr;
  m_renderPass = nullptr;
  m_pipelineLayout = nullptr;
  m_descriptorLayout = nullptr;
  m_sampler = nullptr;
}

bool CRenderBufferPoolVulkan::CreateCaptureResources()
{
  // The pixels are copied one to one, whatever the size of the client's image
  static const std::string vertexSource = R"(#version 450
void main()
{
  vec2 position = vec2((gl_VertexIndex << 1) & 2, gl_VertexIndex & 2);
  gl_Position = vec4(position * 2.0 - 1.0, 0.0, 1.0);
})";
  static const std::string fragmentSource = R"(#version 450
layout(set = 0, binding = 0) uniform sampler2D frame;
layout(location = 0) out vec4 color;
void main()
{
  color = vec4(texelFetch(frame, ivec2(gl_FragCoord.xy), 0).rgb, 1.0);
})";

  auto& device = m_device->GetDevice();
  auto& compiler = m_device->GetShaderCompiler();
  const auto vertex =
      compiler.CompileSource(vertexSource, "capture.vert", vk::ShaderStageFlagBits::eVertex);
  const auto fragment =
      compiler.CompileSource(fragmentSource, "capture.frag", vk::ShaderStageFlagBits::eFragment);
  if (vertex.empty() || fragment.empty())
    return false;

  m_sampler = vk::raii::Sampler(
      device, vk::SamplerCreateInfo({}, vk::Filter::eNearest, vk::Filter::eNearest));
  const vk::DescriptorSetLayoutBinding binding(0, vk::DescriptorType::eCombinedImageSampler, 1,
                                               vk::ShaderStageFlagBits::eFragment);
  m_descriptorLayout =
      vk::raii::DescriptorSetLayout(device, vk::DescriptorSetLayoutCreateInfo({}, binding));
  m_pipelineLayout =
      vk::raii::PipelineLayout(device, vk::PipelineLayoutCreateInfo({}, *m_descriptorLayout));

  const vk::AttachmentDescription attachment(
      {}, vk::Format::eR8G8B8A8Unorm, vk::SampleCountFlagBits::e1, vk::AttachmentLoadOp::eDontCare,
      vk::AttachmentStoreOp::eStore, vk::AttachmentLoadOp::eDontCare,
      vk::AttachmentStoreOp::eDontCare, vk::ImageLayout::eUndefined,
      vk::ImageLayout::eShaderReadOnlyOptimal);
  const vk::AttachmentReference reference(0, vk::ImageLayout::eColorAttachmentOptimal);
  const vk::SubpassDescription subpass({}, vk::PipelineBindPoint::eGraphics, {}, reference);
  const vk::SubpassDependency dependency(
      0, VK_SUBPASS_EXTERNAL, vk::PipelineStageFlagBits::eColorAttachmentOutput,
      vk::PipelineStageFlagBits::eFragmentShader, vk::AccessFlagBits::eColorAttachmentWrite,
      vk::AccessFlagBits::eShaderRead);
  m_renderPass =
      vk::raii::RenderPass(device, vk::RenderPassCreateInfo({}, attachment, subpass, dependency));

  const vk::raii::ShaderModule vertexModule(
      device, vk::ShaderModuleCreateInfo({}, vertex.size() * sizeof(uint32_t), vertex.data()));
  const vk::raii::ShaderModule fragmentModule(
      device, vk::ShaderModuleCreateInfo({}, fragment.size() * sizeof(uint32_t), fragment.data()));
  const std::array stages{vk::PipelineShaderStageCreateInfo({}, vk::ShaderStageFlagBits::eVertex,
                                                            *vertexModule, "main"),
                          vk::PipelineShaderStageCreateInfo({}, vk::ShaderStageFlagBits::eFragment,
                                                            *fragmentModule, "main")};
  const vk::PipelineVertexInputStateCreateInfo vertexInput;
  const vk::PipelineInputAssemblyStateCreateInfo inputAssembly(
      {}, vk::PrimitiveTopology::eTriangleList);
  const vk::PipelineViewportStateCreateInfo viewport({}, 1, nullptr, 1, nullptr);
  vk::PipelineRasterizationStateCreateInfo rasterization;
  rasterization.setPolygonMode(vk::PolygonMode::eFill)
      .setCullMode(vk::CullModeFlagBits::eNone)
      .setLineWidth(1.0f);
  const vk::PipelineMultisampleStateCreateInfo multisample;
  vk::PipelineColorBlendAttachmentState blendAttachment;
  blendAttachment.setColorWriteMask(
      vk::ColorComponentFlagBits::eR | vk::ColorComponentFlagBits::eG |
      vk::ColorComponentFlagBits::eB | vk::ColorComponentFlagBits::eA);
  const vk::PipelineColorBlendStateCreateInfo blend({}, VK_FALSE, vk::LogicOp::eCopy,
                                                    blendAttachment);
  const std::array dynamicStates{vk::DynamicState::eViewport, vk::DynamicState::eScissor};
  const vk::PipelineDynamicStateCreateInfo dynamic({}, dynamicStates);

  vk::GraphicsPipelineCreateInfo pipelineInfo;
  pipelineInfo.setStages(stages)
      .setPVertexInputState(&vertexInput)
      .setPInputAssemblyState(&inputAssembly)
      .setPViewportState(&viewport)
      .setPRasterizationState(&rasterization)
      .setPMultisampleState(&multisample)
      .setPColorBlendState(&blend)
      .setPDynamicState(&dynamic)
      .setLayout(*m_pipelineLayout)
      .setRenderPass(*m_renderPass);
  m_pipeline = vk::raii::Pipeline(device, nullptr, pipelineInfo);
  return true;
}

IRenderBuffer* CRenderBufferPoolVulkan::GetBuffer(unsigned int width, unsigned int height)
{
  if (!IsConfigured() || !m_device)
    return nullptr;

  auto buffer = std::make_unique<CRenderBufferVulkanClient>();
  buffer->Allocate(AV_PIX_FMT_NONE, width, height);
  buffer->Acquire(GetPtr());
  buffer->Update();
  return buffer.release();
}

void CRenderBufferPoolVulkan::Return(IRenderBuffer* buffer)
{
  // Captures go with the GPU objects that the device retires once the frames using them are done
  delete buffer;
}

bool CRenderBufferPoolVulkan::GetDeviceInfo(DeviceInfo& info) const
{
  const auto* context = GetRenderSystem().GetAddonContext();
  if (!context || !m_device)
    return false;

  const auto queue = m_device->GetCoreQueue();
  info.instance = reinterpret_cast<VkInstance>(context->instance);
  info.physicalDevice = reinterpret_cast<VkPhysicalDevice>(context->physicalDevice);
  info.device = reinterpret_cast<VkDevice>(context->device);
  info.queue = static_cast<VkQueue>(**queue.queue);
  info.queueFamily = queue.family;
  info.queueIndex = queue.index;
  info.getInstanceProcAddr = vkGetInstanceProcAddr;
  info.getDeviceProcAddr = reinterpret_cast<PFN_vkGetDeviceProcAddr>(
      vkGetInstanceProcAddr(info.instance, "vkGetDeviceProcAddr"));
  return true;
}

bool CRenderBufferPoolVulkan::AdoptDevice(const VkDeviceCreateInfo& createInfo)
{
  if (!m_device)
    return false;

  return m_device->AcceptsDeviceCreateInfo(createInfo);
}

void CRenderBufferPoolVulkan::LockQueue()
{
  m_device->GetCoreQueue().lock->lock();
}

void CRenderBufferPoolVulkan::UnlockQueue()
{
  m_device->GetCoreQueue().lock->unlock();
}

uint32_t CRenderBufferPoolVulkan::GetSyncIndex() const
{
  return m_syncIndex;
}

uint32_t CRenderBufferPoolVulkan::GetSyncIndexMask() const
{
  return (1u << SYNC_INDICES) - 1;
}

void CRenderBufferPoolVulkan::WaitSyncIndex()
{
  std::shared_ptr<VulkanCaptureSync> sync;
  {
    std::unique_lock lock(m_mutex);
    sync = std::move(m_slots[m_syncIndex]);
  }
  if (sync)
    sync->Wait();
}

void CRenderBufferPoolVulkan::SetImage(VulkanClientImage image)
{
  std::unique_lock lock(m_mutex);
  m_pending = std::move(image);
}

void CRenderBufferPoolVulkan::SetCommandBuffers(std::vector<vk::CommandBuffer> commandBuffers)
{
  std::unique_lock lock(m_mutex);
  m_commandBuffers = std::move(commandBuffers);
}

void CRenderBufferPoolVulkan::SetSignalSemaphore(vk::Semaphore semaphore)
{
  std::unique_lock lock(m_mutex);
  m_signalSemaphore = semaphore;
}

IRenderBuffer* CRenderBufferPoolVulkan::CaptureClientFrame(IRenderBuffer* clientBuffer,
                                                           unsigned int width,
                                                           unsigned int height)
{
  std::optional<VulkanClientImage> image;
  std::vector<vk::CommandBuffer> clientCommands;
  vk::Semaphore signal;
  uint32_t syncIndex;
  {
    std::unique_lock lock(m_mutex);
    image = std::move(m_pending);
    m_pending.reset();
    clientCommands = std::move(m_commandBuffers);
    m_commandBuffers.clear();
    signal = std::exchange(m_signalSemaphore, vk::Semaphore{});
    syncIndex = m_syncIndex;
  }
  if (!image || !m_device || !m_commandPool || !*m_pipeline)
    return nullptr;

  auto buffer = std::make_unique<CRenderBufferVulkanCapture>();
  if (!buffer->Allocate(AV_PIX_FMT_NONE, width, height))
    return nullptr;

  auto sync = std::make_shared<VulkanCaptureSync>();
  sync->poolLock = m_commandPoolMutex;
  std::unique_lock poolGuard(*m_commandPoolMutex);
  try
  {
    auto& device = m_device->GetDevice();
    sync->pool = m_commandPool;
    sync->commandBuffer = std::make_unique<vk::raii::CommandBuffer>(std::move(
        vk::raii::CommandBuffers(device, vk::CommandBufferAllocateInfo(
                                             **m_commandPool, vk::CommandBufferLevel::ePrimary, 1))
            .front()));
    sync->fence = std::make_unique<vk::raii::Fence>(device, vk::FenceCreateInfo{});

    auto& commandBuffer = *sync->commandBuffer;
    commandBuffer.begin(vk::CommandBufferBeginInfo(vk::CommandBufferUsageFlagBits::eOneTimeSubmit));

    // makes what the client wrote visible even when it passed no semaphore
    const vk::MemoryBarrier visible(vk::AccessFlagBits::eMemoryWrite,
                                    vk::AccessFlagBits::eShaderRead);
    commandBuffer.pipelineBarrier(vk::PipelineStageFlagBits::eAllCommands,
                                  vk::PipelineStageFlagBits::eFragmentShader, {}, visible, {}, {});

    auto& texture = static_cast<CTextureVulkan&>(*buffer->GetTexture());
    const vk::Extent2D extent(width, height);
    const vk::DescriptorPoolSize poolSize(vk::DescriptorType::eCombinedImageSampler, 1);
    sync->descriptorPool = std::make_unique<vk::raii::DescriptorPool>(
        device, vk::DescriptorPoolCreateInfo(vk::DescriptorPoolCreateFlagBits::eFreeDescriptorSet,
                                             1, poolSize));
    sync->descriptorSets = std::make_unique<vk::raii::DescriptorSets>(
        device, vk::DescriptorSetAllocateInfo(**sync->descriptorPool, *m_descriptorLayout));
    const vk::DescriptorImageInfo imageInfo(*m_sampler, image->view, image->layout);
    device.updateDescriptorSets(vk::WriteDescriptorSet(*sync->descriptorSets->front(), 0, 0,
                                                       vk::DescriptorType::eCombinedImageSampler,
                                                       imageInfo),
                                {});
    sync->framebuffer = std::make_unique<vk::raii::Framebuffer>(
        device,
        vk::FramebufferCreateInfo({}, *m_renderPass, *texture.GetImageView(), width, height, 1));

    commandBuffer.beginRenderPass(
        vk::RenderPassBeginInfo(*m_renderPass, **sync->framebuffer, vk::Rect2D({0, 0}, extent)),
        vk::SubpassContents::eInline);
    commandBuffer.bindPipeline(vk::PipelineBindPoint::eGraphics, *m_pipeline);
    commandBuffer.bindDescriptorSets(vk::PipelineBindPoint::eGraphics, *m_pipelineLayout, 0,
                                     *sync->descriptorSets->front(), {});
    commandBuffer.setViewport(0, vk::Viewport(0.0f, 0.0f, static_cast<float>(width),
                                              static_cast<float>(height), 0.0f, 1.0f));
    commandBuffer.setScissor(0, vk::Rect2D({0, 0}, extent));
    commandBuffer.draw(3, 1, 0, 0);
    commandBuffer.endRenderPass();
    // the client's next frame is not to start before the image has been read
    commandBuffer.pipelineBarrier(vk::PipelineStageFlagBits::eFragmentShader,
                                  vk::PipelineStageFlagBits::eAllCommands, {}, vk::MemoryBarrier{},
                                  {}, {});
    commandBuffer.end();

    std::vector<vk::CommandBuffer> commands = std::move(clientCommands);
    commands.push_back(*commandBuffer);
    const std::vector<vk::PipelineStageFlags> waitStages(
        image->semaphores.size(), vk::PipelineStageFlagBits::eFragmentShader);
    vk::SubmitInfo submitInfo(image->semaphores, waitStages, commands);
    if (signal)
      submitInfo.setSignalSemaphores(signal);

    const auto queue = m_device->GetCoreQueue();
    std::lock_guard lock(*queue.lock);
    queue.queue->submit(submitInfo, **sync->fence);
  }
  catch (const vk::SystemError& err)
  {
    CLog::LogF(LOGERROR, "Copying the client's frame failed: {}", err.what());
    // never submitted, so nothing will signal it
    sync->fence.reset();
    return nullptr;
  }

  // dropping an old sync takes the lock too
  poolGuard.unlock();

  buffer->SetSync(sync);
  {
    std::unique_lock lock(m_mutex);
    m_slots[syncIndex] = sync;
    m_syncIndex = (syncIndex + 1) % SYNC_INDICES;
  }

  buffer->Acquire(GetPtr());
  buffer->Update();
  return buffer.release();
}

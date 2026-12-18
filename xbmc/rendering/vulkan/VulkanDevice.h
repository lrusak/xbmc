/*
 *  Copyright (C) 2005-2018 Team Kodi
 *  This file is part of Kodi - https://kodi.tv
 *
 *  SPDX-License-Identifier: GPL-2.0-or-later
 *  See LICENSES/README.md for more information.
 */

#pragma once

#include "VulkanCapabilities.h"
#include "VulkanRenderTarget.h"
#include "VulkanShaderCompiler.h"
#include "utils/Geometry.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <concepts>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <variant>
#include <vector>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <vulkan/vulkan_raii.hpp>

namespace KODI
{
namespace RENDERING
{
namespace VULKAN
{

struct Vertex;
class CVulkanDevice;
class CVulkanResources;

//! \brief Base of the objects that are not Vulkan handles but have to outlive the frames in flight
class IVulkanRetirable
{
public:
  virtual ~IVulkanRetirable() = default;
};

//! \brief The objects that the device can retire, monostate is one that is destroyed
using CVulkanRetired = std::variant<std::monostate,
                                    std::unique_ptr<vk::raii::Buffer>,
                                    std::unique_ptr<vk::raii::CommandBuffer>,
                                    std::unique_ptr<vk::raii::DescriptorPool>,
                                    std::unique_ptr<vk::raii::DescriptorSet>,
                                    std::unique_ptr<vk::raii::DescriptorSetLayout>,
                                    std::unique_ptr<vk::raii::DeviceMemory>,
                                    std::unique_ptr<vk::raii::Image>,
                                    std::unique_ptr<vk::raii::ImageView>,
                                    std::unique_ptr<vk::raii::Pipeline>,
                                    std::unique_ptr<vk::raii::PipelineLayout>,
                                    std::unique_ptr<vk::raii::Sampler>,
                                    std::unique_ptr<vk::raii::SamplerYcbcrConversion>,
                                    std::unique_ptr<IVulkanRetirable>>;

//! \brief The types of the objects that the device can retire
template<typename T>
concept Retirable = std::constructible_from<CVulkanRetired, std::unique_ptr<T>>;

/*!
 * \brief Hands an object to the device when it is released, so that it is destroyed once the
 *        frames that can use it are done
 */
struct CVulkanRetire
{
  CVulkanDevice* device{nullptr};

  template<Retirable T>
  void operator()(T* object) const;
};

//! \brief Owns a GPU resource that is destroyed after the frames in flight are done with it
template<Retirable T>
using CVulkanUnique = std::unique_ptr<T, CVulkanRetire>;

class CVulkanDevice
{
public:
  //! \brief The number of frames the CPU can be ahead of the GPU
  static constexpr uint32_t FRAMES_IN_FLIGHT{2};

  CVulkanDevice();
  ~CVulkanDevice();

  //! \brief Wait for the GPU and destroy everything that was retired, except what the draws
  //! recorded for the current frame can use
  void WaitIdle();

  template<Retirable T, typename... Args>
  CVulkanUnique<T> MakeUnique(Args&&... args)
  {
    return CVulkanUnique<T>(new T(std::forward<Args>(args)...), CVulkanRetire{this});
  }

  //! \brief Destroy the object once no frame in flight can use it, can be called from any thread
  template<Retirable T>
  void Retire(std::unique_ptr<T> object)
  {
    AddRetired(CVulkanRetired(std::move(object)));
  }

  //! \brief Select the GPU that can draw to the surface
  //! \param instanceApiVersion the version the instance was created with
  void CreatePhysicalDevice(const vk::raii::Instance& instance,
                            const vk::raii::SurfaceKHR& surface,
                            uint32_t instanceApiVersion);
  void CreateLogicalDevice(const vk::raii::SurfaceKHR& surface);
  void CreateSwapChain(const vk::raii::SurfaceKHR& surface, const vk::Extent2D& extent);
  void CreateRenderTarget();

  void CreateCommandPool();
  CVulkanResources& GetResources() { return *m_resources; }

  /*!
   * \brief Copy vertices to a per frame buffer that is recycled once the frame is presented
   * \return false if the buffer for this frame is full
   */
  bool AllocateFrameVertices(const std::vector<Vertex>& vertices,
                             vk::Buffer& buffer,
                             vk::DeviceSize& offset);

  //! \brief A secondary command buffer that is recycled once the frame is presented
  vk::raii::CommandBuffer& AcquireFrameCommandBuffer();
  void ClearColor(const std::array<float, 4>& color);

  bool IsImageAcquired() const { return m_imageAcquired; }

  void CreateSyncObjects();

  /*!
   * \brief Read back what was drawn to the swapchain image since the frame began
   * \details Submits the draws recorded so far and waits for them, what is drawn afterwards goes
   * on top of them.
   * \return the BGRA pixels of the region without padding between the rows, null on failure
   */
  std::unique_ptr<uint8_t[]> ReadFrame(const vk::Rect2D& region);

  //! \brief Acquire the image of the frame, false if the swapchain has to be recreated
  bool Begin();
  void End();
  //! \brief Present the frame, false if no frame was submitted
  bool Present();

  //! \brief The GPU stopped responding: frames still run but what is drawn is dropped, and the
  //!        device does not recover
  bool IsDeviceLost() const { return m_deviceLost; }
  void OnDeviceLost(const vk::DeviceLostError& err);

  //! \brief Set when the swapchain no longer matches the surface
  bool NeedsSwapchainRecreate() const { return m_swapchainOutOfDate; }

  void AddFrameCommandBuffer(const vk::raii::CommandBuffer& commandBuffer)
  {
    CurrentPass().buffers.emplace_back(*commandBuffer);
  }
  //! \brief Take a buffer back out of the frame, if it was not submitted yet
  void RemoveFrameCommandBuffer(vk::CommandBuffer commandBuffer);

  /*!
   * \brief Record the draws until EndOffscreenPass() to a target other than the swapchain
   * \details The pass runs before the swapchain pass, so it can only read images that nothing
   * draws to in the frame, or the output of an earlier offscreen pass. The viewport, scissor and
   * projection are those of the target until the pass ends.
   * \param framebufferIndex the framebuffer of the target to draw to
   */
  void BeginOffscreenPass(const CVulkanRenderTarget& target, uint32_t framebufferIndex);
  void EndOffscreenPass();

  CVulkanCapabilities& GetCapabilities() { return *m_capabilities; }
  CVulkanShaderCompiler& GetShaderCompiler() { return *m_shaderCompiler; }
  vk::raii::PipelineCache& GetPipelineCache() { return *m_pipelineCache; }

  vk::raii::Device& GetDevice() { return *m_device; }
  //! \brief True if something was drawn since the frame began
  bool HasFrameCommands() const
  {
    return m_frameRead ||
           std::ranges::any_of(m_passes,
                               [](const FramePass& pass) { return !pass.buffers.empty(); }) ||
           std::ranges::any_of(m_offscreenPasses,
                               [](const FramePass& pass) { return !pass.buffers.empty(); });
  }
  uint32_t GetGraphicsQueueFamilyIndex() const { return m_graphicsQueueFamilyIndex; }
  vk::raii::PhysicalDevice& GetPhysicalDevice() { return *m_physicalDevice; }

  /*!
   * \brief A queue for code outside the render system that submits its own work
   *
   * It is a queue of its own when the graphics family has a spare one and otherwise
   * the graphics queue. Whoever submits on it holds \ref lock, which Kodi's own
   * submits to the same queue also take.
   */
  struct CoreQueue
  {
    vk::raii::Queue* queue{nullptr};
    uint32_t family{0};
    uint32_t index{0};
    std::mutex* lock{nullptr};
  };
  CoreQueue GetCoreQueue();

  /*!
   * \brief Whether a device that the caller wanted created is this device
   *
   * Code that makes its own device can be given this one if it has what the code asks for.
   * The core queue is the graphics queue from then on, since the code's own queues are the
   * family's others.
   */
  bool AcceptsDeviceCreateInfo(const vk::DeviceCreateInfo& createInfo);

  /*! \brief Submit to the graphics queue, serialised with the core queue */
  void SubmitGraphics(const vk::SubmitInfo& submitInfo, vk::Fence fence);
  vk::raii::CommandPool& GetCommandPool() { return *m_commandPool; }

  //! \brief Incremented for every presented frame
  uint64_t GetFrameNumber() const { return m_frameNumber; }

  size_t GetSwapchainImagesSize() { return m_images.size(); }

  uint32_t GetImageIndex() { return m_imageIndex; }

  //! \brief The viewport and the scissor rectangle the draws are recorded with
  //! \param rect in pixels, with the origin at the top left
  void SetViewport(const CRect& rect);
  void GetViewport(CRect& rect) const;
  void SetScissor(const CRect& rect);
  void ResetScissor();
  const vk::Viewport& GetViewport() const { return m_viewport; }
  const vk::Rect2D& GetScissor() const { return m_scissor; }

  //! \brief The projection the draws are recorded with, as a push constant
  void SetProjection(const glm::mat4& projection) { m_projection = projection; }
  const glm::mat4& GetProjection() const { return m_projection; }

  //! \brief The size of the swapchain images
  const vk::Extent2D& GetExtent() const { return m_extent; }

  //! \brief Record a barrier before the passes of this frame, for images that something else wrote
  void AddFrameBarrier(const vk::ImageMemoryBarrier& barrier)
  {
    m_frameBarriers.push_back(barrier);
  }

  //! \brief The target that draws are recorded for
  const CVulkanRenderTarget& GetRenderTarget() const { return *CurrentPass().target; }
  //! \brief The framebuffer of the current target that draws are recorded for
  uint32_t GetFramebufferIndex() const { return CurrentPass().framebufferIndex; }

private:
  //! \brief The format and color space of the swapchain, none if the surface has no usable one
  static std::optional<vk::SurfaceFormatKHR> ChooseSurfaceFormat(
      const std::vector<vk::SurfaceFormatKHR>& available);

  std::unique_ptr<vk::raii::CommandPool> CreateUniqueCommandPool();
  void LoadPipelineCache();
  void SavePipelineCache();
  bool BeginFrame();
  void EndFrame();
  bool PresentFrame();
  void WaitForImage();
  void RecordFrameCommandBuffer();
  void RecordFramePasses(const vk::raii::CommandBuffer& commandBuffer);
  std::unique_ptr<uint8_t[]> SubmitAndReadFrame(const vk::Rect2D& region);

  std::unique_ptr<vk::raii::PhysicalDevice> m_physicalDevice;
  std::unique_ptr<CVulkanCapabilities> m_capabilities;
  std::unique_ptr<CVulkanShaderCompiler> m_shaderCompiler;
  std::vector<vk::QueueFamilyProperties> m_queueFamilyProperties;

  uint32_t m_graphicsQueueFamilyIndex{0};
  uint32_t m_presentQueueFamilyIndex{0};

  std::unique_ptr<vk::raii::Device> m_device;
  std::unique_ptr<vk::raii::PipelineCache> m_pipelineCache;

  std::unique_ptr<vk::raii::Queue> m_graphicsQueue;
  std::unique_ptr<vk::raii::Queue> m_presentQueue;
  std::unique_ptr<vk::raii::Queue> m_coreQueue;
  uint32_t m_coreQueueIndex{0};
  bool m_coreSharesGraphicsQueue{false};
  std::vector<uint32_t> m_createdQueueCounts;
  vk::PhysicalDeviceFeatures m_enabledFeatures;

  // Held for every submit and present Kodi makes, and by the core for its own queue when it
  // is the graphics queue. Device-wide calls take both.
  std::mutex m_queueMutex;
  std::mutex m_coreQueueMutex;

  vk::SurfaceFormatKHR m_surfaceFormat;

  std::unique_ptr<vk::raii::SwapchainKHR> m_swapChain;
  std::vector<vk::Image> m_images;
  std::vector<vk::raii::ImageView> m_imageViews;

  //! \brief The stencil attachments of the render target, one for each swapchain image
  struct StencilAttachment
  {
    CVulkanUnique<vk::raii::Image> image;
    CVulkanUnique<vk::raii::DeviceMemory> memory;
    CVulkanUnique<vk::raii::ImageView> view;
  };
  std::vector<StencilAttachment> m_stencilAttachments;

  std::unique_ptr<CVulkanRenderTarget> m_renderTarget;

  std::unique_ptr<vk::raii::CommandPool> m_commandPool;
  std::unique_ptr<CVulkanResources> m_resources;

  //! \brief The draws of a frame that go to one target, recorded as secondary command buffers
  struct FramePass
  {
    const CVulkanRenderTarget* target;
    uint32_t framebufferIndex;
    std::vector<vk::CommandBuffer> buffers;
    //! \brief Keep what is in the image instead of clearing it
    bool load{false};
  };
  //! \brief The passes of the frame in the order they run, the last is the one draws are added to
  std::vector<FramePass> m_passes;
  //! \brief The passes that run before m_passes, and the one that draws are added to
  std::vector<FramePass> m_offscreenPasses;
  std::optional<size_t> m_activeOffscreenPass;
  struct SavedState
  {
    vk::Viewport viewport;
    vk::Rect2D scissor;
    glm::mat4 projection;
  } m_savedState;
  FramePass& CurrentPass()
  {
    return m_activeOffscreenPass ? m_offscreenPasses[*m_activeOffscreenPass] : m_passes.back();
  }
  const FramePass& CurrentPass() const
  {
    return m_activeOffscreenPass ? m_offscreenPasses[*m_activeOffscreenPass] : m_passes.back();
  }
  //! \brief Start the passes of the next frame with the swapchain pass
  void ResetFramePasses();
  std::vector<vk::ImageMemoryBarrier> m_frameBarriers;
  std::vector<vk::raii::CommandBuffer> m_frameCommandBuffers;

  struct RetiredObject
  {
    uint64_t frame;
    CVulkanRetired object;
  };
  std::mutex m_retiredMutex;
  std::vector<RetiredObject> m_retired;
  void AddRetired(CVulkanRetired object);

  enum class ReleaseMode
  {
    FramesDone, //!< only what the frames that are done with it could use
    Submitted, //!< only what was retired before the current frame, when nothing runs on the GPU
    All, //!< everything, when nothing runs on the GPU and no draws are recorded
  };
  void ReleaseRetired(ReleaseMode mode);

  // recorded and written by one frame, reused once its fence has signaled
  struct FrameResources
  {
    std::vector<vk::raii::CommandBuffer> secondaryCommandBuffers;
    size_t secondaryCommandBuffersUsed{0};

    CVulkanUnique<vk::raii::Buffer> vertexBuffer;
    CVulkanUnique<vk::raii::DeviceMemory> vertexMemory;
    uint8_t* vertexData{nullptr};
    vk::DeviceSize vertexOffset{0};
  };
  std::array<FrameResources, FRAMES_IN_FLIGHT> m_frameResources;
  FrameResources& CurrentFrameResources() { return m_frameResources[m_currentFrame]; }

  std::atomic<uint64_t> m_frameNumber{0};

  std::array<std::unique_ptr<vk::raii::Fence>, FRAMES_IN_FLIGHT> m_inFlightFences;
  std::map<uint32_t, vk::raii::Fence*> m_imagesInFlightFences;
  std::vector<vk::raii::Semaphore> m_imageAvailableSemaphores;
  std::vector<vk::raii::Semaphore> m_renderFinishedSemaphores;

  glm::mat4 m_projection{1.0f};

  vk::Extent2D m_extent;
  vk::Viewport m_viewport;
  vk::Rect2D m_scissor;

  uint32_t m_imageIndex = 0;
  bool m_imageAcquired{false};
  bool m_canReadFrame{false};
  //! \brief Part of the frame was already submitted by ReadFrame()
  bool m_frameRead{false};
  bool m_swapchainOutOfDate{false};
  uint32_t m_imageCount{0};
  bool m_frameSubmitted{false};
  bool m_deviceLost{false};
  uint32_t m_currentFrame = 0;
};

template<Retirable T>
void CVulkanRetire::operator()(T* object) const
{
  if (!device)
  {
    delete object;
    return;
  }

  device->Retire(std::unique_ptr<T>(object));
}

} // namespace VULKAN
} // namespace RENDERING
} // namespace KODI

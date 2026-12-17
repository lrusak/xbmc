/*
 *  Copyright (C) 2026 Team Kodi
 *  This file is part of Kodi - https://kodi.tv
 *
 *  SPDX-License-Identifier: GPL-2.0-or-later
 *  See LICENSES/README.md for more information.
 */

#ifndef C_API_GUI_VULKAN_H
#define C_API_GUI_VULKAN_H

#include <stdint.h>

#ifdef __cplusplus
extern "C"
{
#endif /* __cplusplus */

//! The value of KODI_VULKAN_CONTEXT::version
#define KODI_VULKAN_CONTEXT_VERSION 1

//! Value of KODI_VULKAN_CONTEXT::magic, to tell the struct from the context of another
//! render system, which an add-on gets through the same ADDON_HARDWARE_CONTEXT pointer
#define KODI_VULKAN_CONTEXT_MAGIC 0x4B564B31 /* 'KVK1' */

  /*!
   * @brief What a visualization or screensaver gets from Kodi to draw with Vulkan.
   *
   * The pointer is the ADDON_HARDWARE_CONTEXT of the instance when Kodi renders with Vulkan.
   * The handles are the ones of Kodi's own VkInstance and VkDevice, as plain integers so that
   * this header doesn't need the Vulkan headers. The first block is fixed while the instance
   * runs. The second block is updated by Kodi before every call of Render() and is only valid
   * inside of it.
   *
   * Render() records into @ref commandBuffer, a secondary command buffer that is already begun
   * with VK_COMMAND_BUFFER_USAGE_RENDER_PASS_CONTINUE_BIT for @ref renderPass, subpass 0, and
   * has the viewport and the scissor of the control set. Kodi ends it and runs it in the
   * frame. The add-on must not end it, must not submit anything for it and must not use the
   * queue while Kodi has it. Pipelines are created against @ref renderPass, or against a
   * compatible render pass. Whatever Render() uses has to stay alive for
   * @ref framesInFlight frames, so per-frame resources are indexed with @ref frameIndex.
   */
  struct KODI_VULKAN_CONTEXT
  {
    uint32_t magic; /*!< KODI_VULKAN_CONTEXT_MAGIC */
    uint32_t version; /*!< KODI_VULKAN_CONTEXT_VERSION */
    uint32_t size; /*!< sizeof() of the struct Kodi was built with */

    /* fixed while the instance runs */
    void* instance; /*!< VkInstance */
    void* physicalDevice; /*!< VkPhysicalDevice */
    void* device; /*!< VkDevice */
    uint32_t graphicsQueueFamily;
    uint32_t apiVersion; /*!< The Vulkan version the instance was created with */
    void* (*getInstanceProcAddr)(void* instance, const char* name); /*!< vkGetInstanceProcAddr */
    uint64_t renderPass; /*!< VkRenderPass of the pass the add-on draws in */
    uint32_t framesInFlight;

    /* updated before every Render() */
    void* commandBuffer; /*!< VkCommandBuffer, secondary and begun, see above */
    uint32_t frameIndex; /*!< 0 .. framesInFlight - 1, changes with every frame */
    uint32_t extentWidth; /*!< Size of the framebuffer in pixels */
    uint32_t extentHeight;
  };

#ifdef __cplusplus
} /* extern "C" */
#endif /* __cplusplus */

#endif /* !C_API_GUI_VULKAN_H */

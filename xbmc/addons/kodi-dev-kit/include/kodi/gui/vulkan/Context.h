/*
 *  Copyright (C) 2026 Team Kodi
 *  This file is part of Kodi - https://kodi.tv
 *
 *  SPDX-License-Identifier: GPL-2.0-or-later
 *  See LICENSES/README.md for more information.
 */

#pragma once

#include "../../AddonBase.h"
#include "../../c-api/gui/vulkan.h"

#ifdef __cplusplus

namespace kodi
{
namespace gui
{
namespace vulkan
{

//==============================================================================
/// @defgroup cpp_kodi_gui_vulkan_Defs_Context struct KODI_VULKAN_CONTEXT
/// @ingroup cpp_kodi_gui_vulkan
/// @brief **What an add-on gets from Kodi to draw with Vulkan**\n
/// The handles of the `VkInstance` and the `VkDevice` of Kodi and the
/// command buffer of the frame, see `kodi/c-api/gui/vulkan.h` for the fields.
//------------------------------------------------------------------------------

//==============================================================================
/// @ingroup cpp_kodi_gui_vulkan
/// @brief Get the Vulkan context out of the device of a visualization or
/// screensaver.
///
/// It has the header @ref kodi/gui/vulkan/Context.h
/// "#include <kodi/gui/vulkan/Context.h>" be included to enjoy it.
///
/// @param[in] device The result of `Device()` of the instance
/// @return The context, `nullptr` if Kodi does not render with Vulkan or with
///         a version of the context that the add-on is not built for
///
///
///-------------------------------------------------------------------------
///
/// **Example:**
/// ~~~~~~~~~~~~~{.cpp}
/// #include <kodi/gui/vulkan/Context.h>
/// ..
/// KODI_VULKAN_CONTEXT* context = kodi::gui::vulkan::GetContext(Device());
/// if (!context)
///   return false; // Kodi does not render with Vulkan
/// ..
/// ~~~~~~~~~~~~~
///
inline KODI_VULKAN_CONTEXT* ATTR_DLL_LOCAL GetContext(kodi::HardwareContext device)
{
  auto* context = static_cast<KODI_VULKAN_CONTEXT*>(device);
  if (!context || context->magic != KODI_VULKAN_CONTEXT_MAGIC ||
      context->version != KODI_VULKAN_CONTEXT_VERSION ||
      context->size < sizeof(KODI_VULKAN_CONTEXT))
    return nullptr;
  return context;
}
//------------------------------------------------------------------------------

} // namespace vulkan
} // namespace gui
} // namespace kodi

#endif /* __cplusplus */

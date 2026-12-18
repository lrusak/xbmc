/*
 *  Copyright (C) 2026 Team Kodi
 *  This file is part of Kodi - https://kodi.tv
 *
 *  SPDX-License-Identifier: GPL-2.0-or-later
 *  See LICENSES/README.md for more information.
 */

#pragma once

#include "addons/kodi-dev-kit/include/kodi/c-api/gui/vulkan.h"

extern "C"
{

  struct AddonGlobalInterface;

  namespace ADDON
  {

  /*!
   * @brief Global gui Add-on to Kodi callback functions
   *
   * To hold the functions of the Vulkan render system that add-ons can use.
   *
   * Related add-on header is "./xbmc/addons/kodi-dev-kit/include/kodi/gui/vulkan/Shader.h"
   */
  struct Interface_GUIVulkan
  {
    static void Init(AddonGlobalInterface* addonInterface);
    static void DeInit(AddonGlobalInterface* addonInterface);

    /*!
     * @brief callback functions from add-on to kodi
     *
     * @note For add of new functions use the "_" style to identify direct a
     * add-on callback function. Everything with CamelCase is only for the
     * usage in Kodi only.
     *
     * The parameter `kodiBase` is used to become the pointer for a `CAddonDll`
     * class.
     */
    //@{
    static KODI_GUI_VULKAN_SHADER_HANDLE compile_glsl(KODI_HANDLE kodiBase,
                                                      const char* source,
                                                      const char* name,
                                                      enum KODI_VULKAN_SHADER_STAGE stage);
    static const uint32_t* shader_get_code(KODI_HANDLE kodiBase,
                                           KODI_GUI_VULKAN_SHADER_HANDLE shader,
                                           size_t* words);
    static const char* shader_get_log(KODI_HANDLE kodiBase, KODI_GUI_VULKAN_SHADER_HANDLE shader);
    static void shader_release(KODI_HANDLE kodiBase, KODI_GUI_VULKAN_SHADER_HANDLE shader);
    //@}
  };

  } /* namespace ADDON */
} /* extern "C" */

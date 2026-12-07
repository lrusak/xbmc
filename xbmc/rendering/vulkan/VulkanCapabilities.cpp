/*
 *  Copyright (C) 2026 Team Kodi
 *  This file is part of Kodi - https://kodi.tv
 *
 *  SPDX-License-Identifier: GPL-2.0-or-later
 *  See LICENSES/README.md for more information.
 */

#include "VulkanCapabilities.h"

#include <algorithm>

using namespace KODI::RENDERING::VULKAN;

CVulkanCapabilities::CVulkanCapabilities(const vk::raii::PhysicalDevice& physicalDevice,
                                         uint32_t instanceApiVersion)
  : m_properties(physicalDevice.getProperties()),
    m_extensions(physicalDevice.enumerateDeviceExtensionProperties())
{
  m_apiVersion = std::min(m_properties.apiVersion, instanceApiVersion);

  // the features of a version can only be asked for when the instance has that version
#ifdef VK_VERSION_1_2
  if (m_apiVersion >= VK_API_VERSION_1_2)
  {
    const auto chain =
        physicalDevice.getFeatures2<vk::PhysicalDeviceFeatures2, vk::PhysicalDeviceVulkan11Features,
                                    vk::PhysicalDeviceVulkan12Features>();
    m_features.samplerYcbcrConversion =
        chain.get<vk::PhysicalDeviceVulkan11Features>().samplerYcbcrConversion;
    m_features.timelineSemaphore =
        chain.get<vk::PhysicalDeviceVulkan12Features>().timelineSemaphore;
  }
  else
#endif
      if (m_apiVersion >= VK_API_VERSION_1_1)
  {
    const auto chain =
        physicalDevice.getFeatures2<vk::PhysicalDeviceFeatures2,
                                    vk::PhysicalDeviceSamplerYcbcrConversionFeatures>();
    m_features.samplerYcbcrConversion =
        chain.get<vk::PhysicalDeviceSamplerYcbcrConversionFeatures>().samplerYcbcrConversion;
  }

#ifdef VK_VERSION_1_3
  if (m_apiVersion >= VK_API_VERSION_1_3)
  {
    const auto chain =
        physicalDevice
            .getFeatures2<vk::PhysicalDeviceFeatures2, vk::PhysicalDeviceVulkan13Features>();
    m_features.dynamicRendering = chain.get<vk::PhysicalDeviceVulkan13Features>().dynamicRendering;
  }
#endif
}

bool CVulkanCapabilities::IsExtensionAvailable(std::string_view extension) const
{
  return std::ranges::any_of(m_extensions, [extension](const vk::ExtensionProperties& properties)
                             { return extension == properties.extensionName.data(); });
}

bool CVulkanCapabilities::Enable(const char* extension)
{
  if (!IsExtensionAvailable(extension))
    return false;

  if (!IsEnabled(extension))
    m_enabled.push_back(extension);

  return true;
}

bool CVulkanCapabilities::IsEnabled(std::string_view extension) const
{
  return std::ranges::any_of(m_enabled,
                             [extension](const char* enabled) { return extension == enabled; });
}

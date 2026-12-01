/*
 *  Copyright (C) 2026 Team Kodi
 *  This file is part of Kodi - https://kodi.tv
 *
 *  SPDX-License-Identifier: GPL-2.0-or-later
 *  See LICENSES/README.md for more information.
 */

#pragma once

#include "platform/win10/AsyncHelpers.h"

#include <optional>
#include <type_traits>
#include <utility>

#include <winrt/Windows.ApplicationModel.Core.h>
#include <winrt/Windows.UI.Core.h>

namespace KODI::PLATFORM::WINDOWS10
{
/*!
 * \brief Runs work on the thread of the app's view and waits for it to finish.
 *
 * The CoreWindow and the objects that *::GetForCurrentView() returns only work on that thread,
 * while Kodi runs on threads of its own. Exceptions must not leave the work.
 */
template<typename Work>
auto RunOnViewThread(Work&& work) -> std::invoke_result_t<Work&>
{
  using Result = std::invoke_result_t<Work&>;
  using namespace winrt::Windows::UI::Core;

  const CoreDispatcher dispatcher =
      winrt::Windows::ApplicationModel::Core::CoreApplication::MainView().Dispatcher();
  if (dispatcher.HasThreadAccess())
    return work();

  if constexpr (std::is_void_v<Result>)
  {
    Wait(dispatcher.RunAsync(CoreDispatcherPriority::High, [&work] { work(); }));
  }
  else
  {
    std::optional<Result> result;
    Wait(dispatcher.RunAsync(CoreDispatcherPriority::High, [&] { result.emplace(work()); }));
    return std::move(*result);
  }
}
} // namespace KODI::PLATFORM::WINDOWS10

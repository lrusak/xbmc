/*
 *  Copyright (C) 2005-2018 Team Kodi
 *  This file is part of Kodi - https://kodi.tv
 *
 *  SPDX-License-Identifier: GPL-2.0-or-later
 *  See LICENSES/README.md for more information.
 */

#include "Win10App.h"

#include "ServiceBroker.h"
#include "application/AppEnvironment.h"
#include "application/AppParamParser.h"
#include "application/AppParams.h"
#include "application/Application.h"
#include "application/ApplicationComponents.h"
#include "application/ApplicationPlayer.h"
#include "application/ApplicationSkinHandling.h"
#include "guilib/GUIComponent.h"
#include "guilib/GUIWindowManager.h"
#include "messaging/ApplicationMessenger.h"
#include "pch.h"
#include "platform/Environment.h"
#include "platform/xbmc.h"
#include "rendering/dx/RenderContext.h"
#include "settings/Settings.h"
#include "settings/SettingsComponent.h"
#include "utils/StringUtils.h"
#include "utils/SystemInfo.h"
#include "utils/log.h"
#include "windowing/GraphicContext.h"
#include "windowing/WinSystem.h"
#include "windowing/win10/WinEventsWin10.h"

#include "platform/win32/CharsetConverter.h"

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <exception>
#include <mutex>

#include <malloc.h>
#include <ppltasks.h>
#include <winrt/Windows.Storage.AccessCache.h>

using namespace KODI::PLATFORM::WINDOWS10;
namespace winrt
{
  using namespace Windows::Foundation;
}
using namespace winrt::Windows::ApplicationModel;
using namespace winrt::Windows::ApplicationModel::Core;
using namespace winrt::Windows::ApplicationModel::Activation;
using namespace winrt::Windows::Storage::AccessCache;
using namespace winrt::Windows::UI::Core;
using namespace winrt::Windows::UI::ViewManagement;

namespace
{
// Kodi's logging only exists between CAppEnvironment::SetUp() and TearDown()
std::atomic<bool> s_canLog{false};

void LogMemory(const char* when)
{
  if (!s_canLog)
    return;

  using winrt::Windows::System::MemoryManager;
  const auto report = MemoryManager::GetAppMemoryReport();
  CLog::Log(LOGINFO,
            "UWP memory ({}): usage {} MB, limit {} MB, level {}, private commit {} MB "
            "(peak {} MB), total commit {} MB",
            when, MemoryManager::AppMemoryUsage() >> 20, MemoryManager::AppMemoryUsageLimit() >> 20,
            static_cast<int>(MemoryManager::AppMemoryUsageLevel()),
            report.PrivateCommitUsage() >> 20, report.PeakPrivateCommitUsage() >> 20,
            report.TotalCommitUsage() >> 20);
}

extern "C" IMAGE_DOS_HEADER __ImageBase;

std::string FormatAddress(void* pc)
{
  void* base = nullptr;
  RtlPcToFileHeader(pc, &base);
  const auto address = reinterpret_cast<uintptr_t>(pc);
  if (base == &__ImageBase)
    return StringUtils::Format("kodi+{:#x}", address - reinterpret_cast<uintptr_t>(base));
  if (base)
    return StringUtils::Format("{:#x} (module {:#x} +{:#x})", address,
                               reinterpret_cast<uintptr_t>(base),
                               address - reinterpret_cast<uintptr_t>(base));
  return StringUtils::Format("{:#x} (no module)", address);
}

void LogStack()
{
  void* frames[48];
  const USHORT count = RtlCaptureStackBackTrace(0, 48, frames, nullptr);
  for (USHORT i = 0; i < count; ++i)
    CLog::Log(LOGFATAL, "UWP crash:   #{} {}", i, FormatAddress(frames[i]));
}

LONG WINAPI OnUnhandledException(EXCEPTION_POINTERS* info)
{
  if (!s_canLog)
    return EXCEPTION_CONTINUE_SEARCH;

  const EXCEPTION_RECORD* record = info->ExceptionRecord;
  CLog::Log(LOGFATAL, "UWP crash: exception {:#010x} at {}, thread {}, kodi loaded at {:#x}",
            static_cast<uint32_t>(record->ExceptionCode), FormatAddress(record->ExceptionAddress),
            GetCurrentThreadId(), reinterpret_cast<uintptr_t>(&__ImageBase));
  if (record->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && record->NumberParameters >= 2)
    CLog::Log(LOGFATAL, "UWP crash: {} of address {:#x}",
              record->ExceptionInformation[0] == 0   ? "read"
              : record->ExceptionInformation[0] == 8 ? "execute"
                                                     : "write",
              record->ExceptionInformation[1]);
  LogStack();
  return EXCEPTION_CONTINUE_SEARCH;
}

void OnTerminate()
{
  if (!s_canLog)
    std::abort();

  std::string reason = "no exception";
  if (const std::exception_ptr exception = std::current_exception())
  {
    try
    {
      std::rethrow_exception(exception);
    }
    catch (const winrt::hresult_error& e)
    {
      reason = StringUtils::Format("hresult {:#010x}: {}", static_cast<uint32_t>(e.code().value),
                                   winrt::to_string(e.message()));
    }
    catch (const std::exception& e)
    {
      reason = e.what();
    }
    catch (...)
    {
      reason = "unknown exception";
    }
  }
  CLog::Log(LOGFATAL, "UWP crash: std::terminate ({}), thread {}", reason, GetCurrentThreadId());
  LogStack();
  std::abort();
}

// Window that was active when the skin was unloaded, WINDOW_INVALID while it is loaded
int s_windowBeforeUnload = WINDOW_INVALID;

// Both run on Kodi's thread: on master the view's events are dispatched from Kodi's message pump
void UnloadSkinInBackground()
{
  if (!s_canLog)
    return;

  auto* gui = CServiceBroker::GetGUI();
  const auto appSkin = CServiceBroker::GetAppComponents().GetComponent<CApplicationSkinHandling>();
  const auto appPlayer = CServiceBroker::GetAppComponents().GetComponent<CApplicationPlayer>();
  const char* skip = nullptr;
  const auto messenger = CServiceBroker::GetAppMessenger();
  if (!messenger || !messenger->IsProcessThread())
    skip = "not on Kodi's thread";
  else if (!gui || !gui->GetSkinInfo() || !appSkin)
    skip = "no skin loaded";
  else if (gui->GetWindowManager().IsNested())
    skip = "in a modal dialog";
  else if (appPlayer && appPlayer->IsPlaying())
    skip = "playing";
  if (skip)
  {
    CLog::Log(LOGINFO, "UWP memory: not unloading the skin, {}", skip);
    return;
  }

  s_windowBeforeUnload = gui->GetWindowManager().GetActiveWindow();
  if (s_windowBeforeUnload == WINDOW_INVALID)
    s_windowBeforeUnload = WINDOW_HOME;
  {
    std::unique_lock lock(CServiceBroker::GetWinSystem()->GetGfxContext());
    appSkin->UnloadSkin();
  }
  LogMemory("entered background, skin unloaded");
  _heapmin();
  LogMemory("entered background, heap compacted");
}

void ReloadSkinInForeground()
{
  if (s_windowBeforeUnload == WINDOW_INVALID)
    return;

  const int window = s_windowBeforeUnload;
  s_windowBeforeUnload = WINDOW_INVALID;

  const auto appSkin = CServiceBroker::GetAppComponents().GetComponent<CApplicationSkinHandling>();
  const std::string skin = CServiceBroker::GetSettingsComponent()->GetSettings()->GetString(
      CSettings::SETTING_LOOKANDFEEL_SKIN);
  if (!appSkin->LoadSkin(skin))
  {
    CLog::Log(LOGERROR, "UWP memory: reloading skin {} failed", skin);
    return;
  }
  CServiceBroker::GetGUI()->GetWindowManager().ActivateWindow(window);
  LogMemory("leaving background, skin reloaded");
}
} // namespace

App::App() = default;

// The first method called when the IFrameworkView is being created.
void App::Initialize(const CoreApplicationView& applicationView)
{
  // Register event handlers for app lifecycle. This example includes Activated, so that we
  // can make the CoreWindow active and start rendering on the window.
  applicationView.Activated({ this, &App::OnActivated });

  CoreApplication::Suspending({ this, &App::OnSuspending });
  CoreApplication::Resuming({ this, &App::OnResuming });
  CoreApplication::EnteredBackground(
      [](const auto&, const auto&)
      {
        LogMemory("entered background");
        UnloadSkinInBackground();
      });
  CoreApplication::LeavingBackground(
      [](const auto&, const auto&)
      {
        LogMemory("leaving background");
        ReloadSkinInForeground();
      });
  CoreApplication::UnhandledErrorDetected(
      [](const auto&, const UnhandledErrorDetectedEventArgs& args)
      {
        try
        {
          args.UnhandledError().Propagate();
        }
        catch (const winrt::hresult_error& e)
        {
          if (s_canLog)
            CLog::Log(LOGFATAL, "UWP crash: unhandled error {:#010x}: {}",
                      static_cast<uint32_t>(e.code().value), winrt::to_string(e.message()));
          throw;
        }
      });
  winrt::Windows::System::MemoryManager::AppMemoryUsageLimitChanging(
      [](const auto&, const winrt::Windows::System::AppMemoryUsageLimitChangingEventArgs& args)
      {
        if (s_canLog)
          CLog::Log(LOGINFO, "UWP memory: limit changing from {} MB to {} MB",
                    args.OldLimit() >> 20, args.NewLimit() >> 20);
        LogMemory("limit changing");
      });
  winrt::Windows::System::MemoryManager::AppMemoryUsageIncreased(
      [](const auto&, const auto&) { LogMemory("usage level increased"); });
  // TODO
  // CoreApplication::UnhandledErrorDetected += ref new EventHandler<UnhandledErrorDetectedEventArgs^>(this, &App::OnUnhandledErrorDetected);

  //Initialize COM
  CoInitializeEx(nullptr, COINIT_MULTITHREADED);

  // At this point we have access to the device.
  // We can create the device-dependent resources.
  // Initialise Winsock
  WSADATA wd;
  WSAStartup(MAKEWORD(2, 2), &wd);

  // set up some xbmc specific relationships
  setlocale(LC_NUMERIC, "C");
}

// Called when the CoreWindow object is created (or re-created).
void App::SetWindow(const CoreWindow&)
{
}

// Initializes scene resources, or loads a previously saved app state.
void App::Load(const winrt::hstring&)
{
}

// This method is called after the window becomes active.
void App::Run()
{
  {
    // fix the case then window opened in FS, but current setting is RES_WINDOW
    // the proper way is make window params related to setting, but in this setting isn't loaded yet
    // perhaps we should observe setting changes and change window's Preferred props
    bool fullscreen = ApplicationView::GetForCurrentView().IsFullScreenMode();

    CAppParamParser appParamParser;
    appParamParser.Parse(m_argv.data(), m_argv.size());

    const auto params = appParamParser.GetAppParams();
    params->SetStartFullScreen(fullscreen);

    if (CSysInfo::GetWindowsDeviceFamily() == CSysInfo::Xbox)
      params->SetStandAlone(true);

    // Create and run the app
    CAppEnvironment::SetUp(params);
    s_canLog = true;
    SetUnhandledExceptionFilter(OnUnhandledException);
    std::set_terminate(OnTerminate);
    LogMemory("start");
    auto memoryTimer = winrt::Windows::System::Threading::ThreadPoolTimer::CreatePeriodicTimer(
        [last = std::chrono::steady_clock::now()](const auto&) mutable
        {
          // A long gap means the process was suspended and has been thawed.
          const auto now = std::chrono::steady_clock::now();
          const auto gap = std::chrono::duration_cast<std::chrono::seconds>(now - last);
          last = now;
          LogMemory(gap > std::chrono::seconds(15) ? "periodic, after a gap" : "periodic");
        },
        std::chrono::seconds(10));
    XBMC_Run(true);
    memoryTimer.Cancel();
    s_canLog = false;
    CAppEnvironment::TearDown();
  }

  WSACleanup();
  //CoUninitialize();
}

// Required for IFrameworkView.
// Terminate events do not cause Uninitialize to be called. It will be called if your IFrameworkView
// class is torn down while the app is in the foreground.
void App::Uninitialize()
{
}

void push_back(std::vector<char*> &vec, const std::string &str)
{
  if (!str.empty())
  {
    char *val = new char[str.length() + 1];
    std::strcpy(val, str.c_str());
    vec.push_back(val);
  }
}

// Application lifecycle event handlers.
void App::OnActivated(const CoreApplicationView& applicationView, const IActivatedEventArgs& args)
{
  m_argv.clear();
  push_back(m_argv, "dummy");

  if (args.Kind() == ActivationKind::Launch)
  {
    LaunchActivatedEventArgs launchArgs = args.as<LaunchActivatedEventArgs>();
    if (launchArgs.PrelaunchActivated())
    {
      // opt-out of Prelaunch
      CoreApplication::Exit();
      return;
    }
  }
  // Check for protocol activation
  else if (args.Kind() == ActivationKind::Protocol)
  {
    ProtocolActivatedEventArgs protocolArgs = args.as<ProtocolActivatedEventArgs>();
    winrt::hstring argval = protocolArgs.Uri().ToString();
    // Manipulate arguments …
  }
  // Check for file activation
  else if (args.Kind() == ActivationKind::File)
  {
    FileActivatedEventArgs fileArgs = args.as<FileActivatedEventArgs>();
    if (fileArgs && fileArgs.Files() && fileArgs.Files().Size() > 0)
    {
      using KODI::PLATFORM::WINDOWS::FromW;
      for (auto file : fileArgs.Files())
      {
        if (!StorageApplicationPermissions::FutureAccessList().CheckAccess(file))
        {
          // add file to FAL to get access to it later
          StorageApplicationPermissions::FutureAccessList().Add(file, file.Path());
        }
        std::string filePath = FromW(file.Path().c_str());
        push_back(m_argv, filePath);
      }
    }
  }
}

void App::OnSuspending(const winrt::IInspectable&, const SuspendingEventArgs& args)
{
  // Save app state asynchronously after requesting a deferral. Holding a deferral
  // indicates that the application is busy performing suspending operations. Be
  // aware that a deferral may not be held indefinitely. After about five seconds,
  // the app will be forced to exit.
  SuspendingDeferral deferral = args.SuspendingOperation().GetDeferral();

  Concurrency::create_task(
      [this, deferral]()
      {
        LogMemory("suspending");
        auto windowing = DX::Windowing();
        if (windowing)
          windowing->TrimDevice();
        LogMemory("suspending, after TrimDevice");
        // Insert your code here.
        deferral.Complete();
      });
}

void App::OnResuming(const winrt::IInspectable&, const winrt::IInspectable&)
{
  // Restore any data or state that was unloaded on suspend. By default, data
  // and state are persisted when resuming from suspend. Note that this event
  // does not occur if the app was previously terminated.

  // Insert your code here.
  LogMemory("resuming");
}

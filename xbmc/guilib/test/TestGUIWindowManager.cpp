/*
 *  Copyright (C) 2026 Team Kodi
 *  This file is part of Kodi - https://kodi.tv
 *
 *  SPDX-License-Identifier: GPL-2.0-or-later
 *  See LICENSES/README.md for more information.
 */

#include "ServiceBroker.h"
#include "guilib/GUIComponent.h"
#include "guilib/GUIWindowManager.h"
#include "guilib/WindowIDs.h"
#include "guilib/test/TestGUIStubs.h"
#include "messaging/ApplicationMessenger.h"
#include "messaging/IMessageTarget.h"
#include "messaging/ThreadMessage.h"
#include "threads/Event.h"

#include <chrono>
#include <cstdint>
#include <memory>
#include <thread>
#include <vector>

#include <gtest/gtest.h>

using namespace KODI::MESSAGING;
using namespace std::chrono_literals;

namespace
{
//! \brief Records the messages the window manager would receive on the GUI thread
class CRecordingTarget : public IMessageTarget
{
public:
  int GetMessageMask() override { return TMSG_MASK_WINDOWMANAGER; }
  void OnApplicationMessage(ThreadMessage* msg) override { m_messages.push_back(*msg); }

  std::vector<ThreadMessage> m_messages;
};
} // namespace

TEST(TestGUIWindowManager, ActivateWindowFromTheProcessThreadIsHandedToTheGUIThread)
{
  KODI::GUILIB::TEST::CTestWinSystem winSystem;
  CWinSystemBase* const previousWinSystem = CServiceBroker::GetWinSystem();
  CServiceBroker::RegisterWinSystem(&winSystem);

  const std::shared_ptr<CApplicationMessenger> previousMessenger =
      CServiceBroker::GetAppMessenger();
  const auto messenger = std::make_shared<CApplicationMessenger>();
  CServiceBroker::RegisterAppMessenger(messenger);
  CRecordingTarget target;
  messenger->RegisterReceiver(&target);

  CGUIComponent* const previousGUI = CServiceBroker::GetGUI();
  auto gui = std::make_unique<KODI::GUILIB::TEST::CTestGUIComponent>();

  // The GUI runs on this thread while another one, which is not it, runs the application
  messenger->SetGUIThread(std::this_thread::get_id());
  CEvent start;
  CEvent returned;
  std::thread processThread(
      [&]
      {
        start.Wait();
        gui->GetWindowManager().ActivateWindow(WINDOW_HOME);
        returned.Set();
      });
  messenger->SetProcessThread(processThread.get_id());
  start.Set();

  // the call waits for this thread to handle the message
  const auto deadline = std::chrono::steady_clock::now() + 5s;
  bool didReturn{false};
  while (!(didReturn = returned.Wait(10ms)) && std::chrono::steady_clock::now() < deadline)
    messenger->ProcessWindowMessages();
  if (!didReturn)
    messenger->Cleanup(); // lets a caller blocked in SendMsg return, so it can be joined
  processThread.join();

  gui.reset();
  CServiceBroker::RegisterGUI(previousGUI);
  if (previousMessenger)
    CServiceBroker::RegisterAppMessenger(previousMessenger);
  else
    CServiceBroker::UnregisterAppMessenger();
  if (previousWinSystem)
    CServiceBroker::RegisterWinSystem(previousWinSystem);
  else
    CServiceBroker::UnregisterWinSystem();

  ASSERT_TRUE(didReturn);
  ASSERT_EQ(1u, target.m_messages.size());
  EXPECT_EQ(static_cast<uint32_t>(TMSG_GUI_ACTIVATE_WINDOW), target.m_messages.front().dwMessage);
  EXPECT_EQ(WINDOW_HOME, target.m_messages.front().param1);
}

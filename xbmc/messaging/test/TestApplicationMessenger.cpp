/*
 *  Copyright (C) 2026 Team Kodi
 *  This file is part of Kodi - https://kodi.tv
 *
 *  SPDX-License-Identifier: GPL-2.0-or-later
 *  See LICENSES/README.md for more information.
 */

#include "ServiceBroker.h"
#include "guilib/test/TestGUIStubs.h"
#include "messaging/ApplicationMessenger.h"
#include "messaging/IMessageTarget.h"
#include "messaging/ThreadMessage.h"
#include "threads/Event.h"

#include <chrono>
#include <cstdint>
#include <thread>
#include <vector>

#include <gtest/gtest.h>

using namespace KODI::MESSAGING;

namespace
{
class CRecordingTarget : public IMessageTarget
{
public:
  explicit CRecordingTarget(int mask) : m_mask(mask) {}

  int GetMessageMask() override { return m_mask; }
  void OnApplicationMessage(ThreadMessage* msg) override
  {
    messages.push_back(msg->dwMessage);
    received.Set();
  }

  std::vector<uint32_t> messages;
  CEvent received{true};

private:
  int m_mask;
};

class TestApplicationMessenger : public ::testing::Test
{
protected:
  TestApplicationMessenger() : m_previousWinSystem(CServiceBroker::GetWinSystem())
  {
    // a send only waits for the reply while there is a window system
    CServiceBroker::RegisterWinSystem(&m_winSystem);
    m_messenger.RegisterReceiver(&m_app);
    m_messenger.RegisterReceiver(&m_windows);
  }

  ~TestApplicationMessenger() override
  {
    if (m_previousWinSystem)
      CServiceBroker::RegisterWinSystem(m_previousWinSystem);
    else
      CServiceBroker::UnregisterWinSystem();
  }

  CWinSystemBase* m_previousWinSystem;
  KODI::GUILIB::TEST::CTestWinSystem m_winSystem;
  CApplicationMessenger m_messenger;
  CRecordingTarget m_app{TMSG_MASK_APPLICATION};
  CRecordingTarget m_windows{TMSG_MASK_WINDOWMANAGER};
};
} // namespace

TEST_F(TestApplicationMessenger, GUIMessagesAreQueuedForTheGUIThread)
{
  m_messenger.PostMsg(TMSG_QUIT);
  m_messenger.PostMsg(TMSG_GUI_PREVIOUS_WINDOW);
  m_messenger.PostMsg(TMSG_SETVIDEORESOLUTION);

  m_messenger.ProcessWindowMessages();
  EXPECT_TRUE(m_app.messages == std::vector<uint32_t>{TMSG_SETVIDEORESOLUTION});
  EXPECT_TRUE(m_windows.messages == std::vector<uint32_t>{TMSG_GUI_PREVIOUS_WINDOW});

  m_messenger.ProcessMessages();
  EXPECT_TRUE((m_app.messages == std::vector<uint32_t>{TMSG_SETVIDEORESOLUTION, TMSG_QUIT}));
}

TEST_F(TestApplicationMessenger, SendingFromTheHandlingThreadDoesNotWait)
{
  std::thread other([] {});
  m_messenger.SetProcessThread(other.get_id());
  m_messenger.SetGUIThread(std::this_thread::get_id());

  m_messenger.SendMsg(TMSG_GUI_PREVIOUS_WINDOW);
  EXPECT_TRUE(m_windows.messages == std::vector<uint32_t>{TMSG_GUI_PREVIOUS_WINDOW});

  m_messenger.SetProcessThread(std::this_thread::get_id());
  m_messenger.SetGUIThread(other.get_id());

  m_messenger.SendMsg(TMSG_QUIT);
  EXPECT_TRUE(m_app.messages == std::vector<uint32_t>{TMSG_QUIT});

  other.join();
}

TEST_F(TestApplicationMessenger, SendingToTheGUIThreadHandlesTheProcessThreadsMessagesMeanwhile)
{
  using namespace std::chrono_literals;

  CEvent start;
  std::thread processThread(
      [&]
      {
        start.Wait();
        m_messenger.SendMsg(TMSG_GUI_PREVIOUS_WINDOW);
      });
  m_messenger.SetProcessThread(processThread.get_id());
  m_messenger.SetGUIThread(std::this_thread::get_id());
  start.Set();

  // the sender waits for this thread to handle its message, and handles this one meanwhile
  m_messenger.PostMsg(TMSG_QUIT);
  const bool handled = m_app.received.Wait(5s);

  m_messenger.ProcessWindowMessages();
  processThread.join();

  EXPECT_TRUE(handled);
  EXPECT_TRUE(m_app.messages == std::vector<uint32_t>{TMSG_QUIT});
  EXPECT_TRUE(m_windows.messages == std::vector<uint32_t>{TMSG_GUI_PREVIOUS_WINDOW});
}

TEST_F(TestApplicationMessenger, SendingToTheProcessThreadHandlesTheGUIThreadsMessagesMeanwhile)
{
  using namespace std::chrono_literals;

  CEvent start;
  std::thread guiThread(
      [&]
      {
        start.Wait();
        m_messenger.SendMsg(TMSG_QUIT);
      });
  m_messenger.SetGUIThread(guiThread.get_id());
  m_messenger.SetProcessThread(std::this_thread::get_id());
  start.Set();

  m_messenger.PostMsg(TMSG_GUI_PREVIOUS_WINDOW);
  const bool handled = m_windows.received.Wait(5s);

  m_messenger.ProcessMessages();
  guiThread.join();

  EXPECT_TRUE(handled);
  EXPECT_TRUE(m_windows.messages == std::vector<uint32_t>{TMSG_GUI_PREVIOUS_WINDOW});
  EXPECT_TRUE(m_app.messages == std::vector<uint32_t>{TMSG_QUIT});
}

TEST_F(TestApplicationMessenger, AbortingTheWaitStillHandlesTheProcessThreadsMessages)
{
  using namespace std::chrono_literals;

  CEvent abortEvent;
  CEvent start;
  bool sent{true};
  std::thread processThread(
      [&]
      {
        start.Wait();
        sent = m_messenger.SendMsgAbortable(TMSG_GUI_PREVIOUS_WINDOW, 0, 0, nullptr, abortEvent);
      });
  m_messenger.SetProcessThread(processThread.get_id());
  m_messenger.SetGUIThread(std::this_thread::get_id());
  start.Set();

  m_messenger.PostMsg(TMSG_QUIT);
  const bool handled = m_app.received.Wait(5s);

  // nothing handles the message the sender waits for, so only the abort ends the wait
  abortEvent.Set();
  processThread.join();

  EXPECT_TRUE(handled);
  EXPECT_FALSE(sent);
  EXPECT_TRUE(m_app.messages == std::vector<uint32_t>{TMSG_QUIT});
}

TEST_F(TestApplicationMessenger, WaitingWakesForAMessageForTheProcessThread)
{
  using namespace std::chrono_literals;

  const auto start = std::chrono::steady_clock::now();
  std::thread poster(
      [this]()
      {
        std::this_thread::sleep_for(50ms);
        m_messenger.PostMsg(TMSG_QUIT);
      });
  m_messenger.WaitForMessages(10s);
  poster.join();
  EXPECT_LT(std::chrono::steady_clock::now() - start, 5s);

  m_messenger.ProcessMessages();
  EXPECT_TRUE(m_app.messages == std::vector<uint32_t>{TMSG_QUIT});
}

TEST_F(TestApplicationMessenger, WaitingIgnoresMessagesForTheGUIThread)
{
  using namespace std::chrono_literals;

  m_messenger.PostMsg(TMSG_GUI_PREVIOUS_WINDOW);

  const auto start = std::chrono::steady_clock::now();
  m_messenger.WaitForMessages(100ms);
  EXPECT_GE(std::chrono::steady_clock::now() - start, 90ms);
}

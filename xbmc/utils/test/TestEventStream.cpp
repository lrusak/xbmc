/*
 *  Copyright (C) 2026 Team Kodi
 *  This file is part of Kodi - https://kodi.tv
 *
 *  SPDX-License-Identifier: GPL-2.0-or-later
 *  See LICENSES/README.md for more information.
 */

#include "ServiceBroker.h"
#include "jobs/JobManager.h"
#include "threads/Event.h"
#include "utils/EventStream.h"

#include <chrono>
#include <future>
#include <memory>

#include <gtest/gtest.h>

using namespace std::chrono_literals;

class TestEventStream : public testing::Test
{
protected:
  struct Event
  {
  };

  void SetUp() override
  {
    CServiceBroker::RegisterJobManager(std::make_shared<CJobManager>());
    m_source = std::make_unique<CEventSource<Event>>();
    m_source->Subscribe(&m_busy,
                        [this](const Event&)
                        {
                          m_entered.Set();
                          m_release.Wait(10s);
                        });
    m_source->Publish(Event{});
    ASSERT_TRUE(m_entered.Wait(10s));
  }

  void TearDown() override
  {
    m_release.Set();
    CServiceBroker::GetJobManager()->CancelJobs();
    m_source.reset();
    CServiceBroker::UnregisterJobManager();
  }

  std::future<void> Unsubscribe(int& owner)
  {
    return std::async(std::launch::async, [this, &owner] { m_source->Unsubscribe(&owner); });
  }

  int m_busy{0};
  int m_other{0};
  CEvent m_entered;
  CEvent m_release{true};
  std::unique_ptr<CEventSource<Event>> m_source;
};

TEST_F(TestEventStream, UnsubscribeDoesNotWaitForOtherSubscribers)
{
  m_source->Subscribe(&m_other, [](const Event&) {});
  auto done = Unsubscribe(m_other);
  EXPECT_EQ(done.wait_for(5s), std::future_status::ready);
  m_release.Set();
}

TEST_F(TestEventStream, UnsubscribeWaitsForARunningHandler)
{
  auto done = Unsubscribe(m_busy);
  EXPECT_EQ(done.wait_for(200ms), std::future_status::timeout);
  m_release.Set();
  EXPECT_EQ(done.wait_for(5s), std::future_status::ready);
}

#include "testing/testing.hpp"

#include "drape_frontend/message_queue.hpp"

#include "drape/pointers.hpp"

#include <chrono>
#include <future>

namespace message_queue_tests
{
class TestMessage : public df::Message
{
public:
  Type GetType() const override { return Type::Invalidate; }
};

UNIT_TEST(MessageQueue_CancelBeforeWait)
{
  df::MessageQueue queue;
  queue.CancelWait();

  auto popped = std::async(std::launch::async, [&queue] { return queue.PopMessage(true /* waitForMessage */); });
  bool const isReleased = popped.wait_for(std::chrono::seconds(2)) == std::future_status::ready;
  if (!isReleased)
    queue.PushMessage(make_unique_dp<TestMessage>(), df::MessagePriority::Normal);

  TEST(isReleased, ("A cancellation that comes just before the wait is lost."));
  TEST(popped.get() == nullptr, ());
}

UNIT_TEST(MessageQueue_CancelReleasesOneWait)
{
  df::MessageQueue queue;
  queue.CancelWait();
  TEST(queue.PopMessage(true /* waitForMessage */) == nullptr, ());

  auto popped = std::async(std::launch::async, [&queue] { return queue.PopMessage(true /* waitForMessage */); });
  TEST(popped.wait_for(std::chrono::milliseconds(200)) == std::future_status::timeout, ());

  queue.PushMessage(make_unique_dp<TestMessage>(), df::MessagePriority::Normal);
  TEST(popped.get() != nullptr, ());
}

UNIT_TEST(MessageQueue_CancelKeepsMessages)
{
  df::MessageQueue queue;
  queue.PushMessage(make_unique_dp<TestMessage>(), df::MessagePriority::Normal);
  queue.CancelWait();
  TEST(queue.PopMessage(true /* waitForMessage */) != nullptr, ());
}
}  // namespace message_queue_tests

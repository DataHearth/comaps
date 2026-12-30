#include "testing/testing.hpp"

#include "map/transit/journey_framing.hpp"

#include "geometry/rect2d.hpp"

#include <optional>

namespace journey_framing_tests
{
m2::RectD const kJourney(1.40, 48.50, 1.48, 48.60);
m2::RectD const kOtherJourney(1.40, 48.50, 1.60, 48.60);
m2::RectD const kPart(0.0, 280.0, 1080.0, 1500.0);

void TestFrame(std::optional<JourneyFraming::Frame> const & frame, m2::RectD const & rect,
               std::optional<m2::RectD> const & part)
{
  TEST(frame, ());
  TEST_EQUAL(frame->m_rect, rect, ());
  TEST_EQUAL(frame->m_mapPart, part, ());
}

UNIT_TEST(JourneyFraming_WaitsForTheMapPart)
{
  JourneyFraming framing;
  framing.SetRect(kJourney);
  TEST(!framing.TakeFrame(), ("the panel is not laid out"));
  framing.OnAnswered();
  TEST(!framing.TakeFrame(), ());
  framing.SetMapPart(kPart);
  TestFrame(framing.TakeFrame(), kJourney, kPart);

  TEST(!framing.TakeFrame(), ("once"));
  framing.SetRect(kOtherJourney);
  framing.SetMapPart(kPart);
  TEST(!framing.TakeFrame(), ("the user looks at the map"));
  framing.OnAsked();
  framing.SetRect(kOtherJourney);
  framing.SetMapPart(kPart);
  TEST(!framing.TakeFrame(), ("once per route"));
}

// Without the journeys the panel is not what it will be.
UNIT_TEST(JourneyFraming_MapPartGivenTooEarly)
{
  JourneyFraming framing;
  framing.SetMapPart(kPart);
  framing.SetRect(kJourney);
  TEST(!framing.TakeFrame(), ());
  m2::RectD const later(0.0, 280.0, 1080.0, 1200.0);
  framing.SetMapPart(later);
  TestFrame(framing.TakeFrame(), kJourney, later);
}

// Nothing takes the frame before there is an engine.
UNIT_TEST(JourneyFraming_ReplacedWhileItWaits)
{
  JourneyFraming framing;
  framing.SetRect(kJourney);
  framing.SetMapPart(kPart);
  framing.OnAnswered();
  framing.SetRect(kOtherJourney);
  TestFrame(framing.TakeFrame(), kOtherJourney, kPart);
}

UNIT_TEST(JourneyFraming_PartTooSmall)
{
  for (auto const & small :
       {m2::RectD(0.0, 300.0, 1080.0, 399.0), m2::RectD(0.0, 0.0, 99.0, 1000.0), m2::RectD(0.0, 0.0, 0.0, 0.0)})
  {
    JourneyFraming framing;
    framing.SetRect(kJourney);
    framing.SetMapPart(small);
    TestFrame(framing.TakeFrame(), kJourney, {});
    TEST(!framing.IsWanted(), ());
  }
  JourneyFraming framing;
  framing.SetRect(kJourney);
  m2::RectD const enough(0.0, 0.0, 100.0, 100.0);
  framing.SetMapPart(enough);
  TestFrame(framing.TakeFrame(), kJourney, enough);
}

UNIT_TEST(JourneyFraming_GoneBeforeItIsShown)
{
  JourneyFraming framing;
  framing.SetRect(kJourney);
  framing.SetMapPart(kPart);
  framing.OnAnswered();
  framing.SetRect({});
  TEST(!framing.TakeFrame(), ("nothing to show"));
  framing.OnAnswered();
  TEST(framing.IsWanted(), ("the route that comes instead is"));

  // They come back.
  framing.SetRect(kOtherJourney);
  TEST(!framing.TakeFrame(), ("the panel is laid out again"));
  framing.SetMapPart(kPart);
  TestFrame(framing.TakeFrame(), kOtherJourney, kPart);
  framing.SetRect({});
  TEST(!framing.IsWanted(), ("they were shown"));
}

UNIT_TEST(JourneyFraming_NothingFound)
{
  JourneyFraming framing;
  framing.SetRect({});
  TEST(framing.IsWanted(), ());
  framing.OnAnswered();
  TEST(!framing.IsWanted(), ());
  framing.SetRect(kJourney);
  framing.SetMapPart(kPart);
  TEST(!framing.TakeFrame(), ("nobody asked"));

  framing.OnAsked();
  framing.SetRect(kJourney);
  framing.SetMapPart(kPart);
  TestFrame(framing.TakeFrame(), kJourney, kPart);
}

UNIT_TEST(JourneyFraming_ShownOtherwise)
{
  JourneyFraming framing;
  framing.OnFramed();
  TEST(!framing.IsWanted(), ());
  framing.OnAsked();
  TEST(!framing.IsWanted(), ());
}
}  // namespace journey_framing_tests

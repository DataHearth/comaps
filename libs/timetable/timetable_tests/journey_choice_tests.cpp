#include "testing/testing.hpp"

#include "timetable/journey_choice.hpp"
#include "timetable/timetable_tests_support/journey_network.hpp"

#include "base/stl_helpers.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace journey_choice_tests
{
using namespace timetable;
using namespace timetable::tests_support;

using Kind = JourneyTime::Kind;
using Times = std::vector<uint32_t>;

Date constexpr kTuesday{2026, 12, 15};

// The trips "1" and "1-later" are on line 1 from A to B, "1-long" goes on to D. "2" is on line 2, with the stops of
// "1".
Timetable const & Network()
{
  static Timetable const tt = []
  {
    auto b = FourStops();
    AddRide(b, "1", 0, kStopA, kStopB, Sec(8, 0), Sec(8, 10));
    AddRide(b, "2", 1, kStopA, kStopB, Sec(8, 1), Sec(8, 11));
    AddRide(b, "1-later", 0, kStopA, kStopB, Sec(8, 5), Sec(8, 15));
    AddRide(b, "1-CD", 0, kStopC, kStopD, Sec(8, 0), Sec(8, 10));
    AddRide(b, "2-CD", 1, kStopC, kStopD, Sec(8, 0), Sec(8, 10));
    b.AddTrip("1-long", "", 0 /* route */, 0 /* service */,
              {{kStopA, Sec(8, 0), Sec(8, 0), false},
               {kStopB, Sec(8, 10), Sec(8, 10), false},
               {kStopD, Sec(8, 20), Sec(8, 20), false}});
    return b.Build();
  }();
  return tt;
}

struct Ride
{
  std::string m_tripId;
  uint32_t m_boardPos = 0, m_alightPos = 1;
  uint32_t m_network = 0;
};

// Neither line 1 nor line 2.
Ride const kOtherLine{"1-CD", 0, 1, 1 /* network */};

JourneyRide MakeRide(Ride const & ride)
{
  Timetable const & tt = Network();
  for (PatternIdx pattern = 0; pattern < tt.PatternCount(); ++pattern)
  {
    auto const trips = tt.TripsOf(pattern);
    for (uint32_t i = 0; i < trips.size(); ++i)
    {
      if (tt.TripId(trips[i]) != ride.m_tripId)
        continue;
      JourneyRide result{};
      result.m_network = ride.m_network;
      result.m_serviceDate = kTuesday;
      result.m_pattern = pattern;
      result.m_tripInPattern = i;
      result.m_boardPos = ride.m_boardPos;
      result.m_alightPos = ride.m_alightPos;
      return result;
    }
  }
  TEST(false, ("No trip", ride.m_tripId));
  return {};
}

Journey MakeJourney(uint32_t departureSec, uint32_t arrivalSec, std::vector<Ride> const & rides, uint32_t walkSec = 0)
{
  Journey journey;
  journey.m_departureUtc = JourneyUtc(kTuesday, departureSec);
  journey.m_arrivalUtc = JourneyUtc(kTuesday, arrivalSec);
  for (Ride const & ride : rides)
    journey.m_rides.push_back(MakeRide(ride));
  journey.m_walks.resize(rides.size() + 1);
  journey.m_walks.front().m_sec = walkSec;
  return journey;
}

std::vector<Journey> Choose(std::vector<Journey> candidates, Kind kind = Kind::DepartAt, size_t count = 3)
{
  std::vector<JourneySource> const sources{{"first", &Network()}, {"second", &Network()}};
  return ChooseJourneys(std::move(candidates), kind, sources, count);
}

// In seconds of the day.
Times Departures(std::vector<Journey> const & journeys)
{
  Times times;
  for (Journey const & journey : journeys)
    times.push_back(static_cast<uint32_t>(journey.m_departureUtc - JourneyUtc(kTuesday, 0)));
  return times;
}

Times Arrivals(std::vector<Journey> const & journeys)
{
  Times times;
  for (Journey const & journey : journeys)
    times.push_back(static_cast<uint32_t>(journey.m_arrivalUtc - JourneyUtc(kTuesday, 0)));
  return times;
}

UNIT_TEST(JourneyChoice_Empty)
{
  TEST(Choose({}).empty(), ());
  TEST(Choose({}, Kind::ArriveBy).empty(), ());
  TEST(Choose({MakeJourney(Sec(8, 0), Sec(8, 10), {{"1"}})}, Kind::DepartAt, 0).empty(), ());
}

UNIT_TEST(JourneyChoice_LeavesOutTheDominated)
{
  auto const good = MakeJourney(Sec(8, 0), Sec(8, 30), {{"1"}}, 300);
  for (auto const kind : {Kind::DepartAt, Kind::ArriveBy})
  {
    for (auto const & worse :
         {MakeJourney(Sec(8, 0) - 1, Sec(8, 30), {{"2"}}, 300), MakeJourney(Sec(8, 0), Sec(8, 30) + 1, {{"2"}}, 300),
          MakeJourney(Sec(8, 0), Sec(8, 30), {{"2"}, {"2-CD"}}, 300), MakeJourney(Sec(8, 0), Sec(8, 30), {{"2"}}, 301)})
    {
      for (auto const & candidates : {std::vector{good, worse}, std::vector{worse, good}})
      {
        auto const chosen = Choose(candidates, kind);
        TEST_EQUAL(chosen.size(), 1, ());
        TEST_EQUAL(chosen[0].m_departureUtc, good.m_departureUtc, ());
        TEST_EQUAL(chosen[0].m_arrivalUtc, good.m_arrivalUtc, ());
        TEST_EQUAL(chosen[0].m_rides.size(), 1, ());
        TEST_EQUAL(chosen[0].WalkMinutes(), 5, ());
      }
    }
  }
}

UNIT_TEST(JourneyChoice_KeepsWhatIsBetterOnOnePoint)
{
  auto const base = MakeJourney(Sec(8, 0), Sec(8, 30), {{"1"}, {"1-CD"}}, 300);
  for (auto const & other : {MakeJourney(Sec(8, 0) + 1, Sec(8, 40), {{"2"}, {"2-CD"}, {"1"}}, 400),
                             MakeJourney(Sec(7, 50), Sec(8, 30) - 1, {{"2"}, {"2-CD"}, {"1"}}, 400),
                             MakeJourney(Sec(7, 58), Sec(8, 31), {{"2"}}, 400),
                             MakeJourney(Sec(8, 0), Sec(8, 30), {{"2"}, {"2-CD"}, {"1"}}, 0)})
  {
    TEST_EQUAL(Choose({base, other}).size(), 2, ());
    TEST_EQUAL(Choose({other, base}).size(), 2, ());
  }
}

// Seen from Capitole to Rangueil: line A the wrong way, line A back, then B, next to A then B with a minute more to
// walk.
UNIT_TEST(JourneyChoice_LeavesOutTheBeaten)
{
  auto const detour = [](uint32_t walkMinutes)
  { return MakeJourney(Sec(13, 55), Sec(14, 28), {{"1"}, {"1-later"}, {"2"}}, walkMinutes * 60); };
  auto const straight = [](uint32_t walkMinutes)
  { return MakeJourney(Sec(13, 58), Sec(14, 22), {{"1"}, {"2"}}, walkMinutes * 60); };
  Times const onlyStraight{Sec(13, 58)}, both{Sec(13, 55), Sec(13, 58)};
  for (auto const kind : {Kind::DepartAt, Kind::ArriveBy})
  {
    TEST_EQUAL(Departures(Choose({detour(5), straight(6)}, kind)), onlyStraight, ());
    TEST_EQUAL(Departures(Choose({straight(6), detour(5)}, kind)), onlyStraight, ());
    // Nine minutes longer, with a ride more, is worth fourteen minutes of walk.
    TEST_EQUAL(Departures(Choose({detour(0), straight(13)}, kind)), onlyStraight, ());
    TEST_EQUAL(Departures(Choose({detour(0), straight(14)}, kind)), both, ("It costs as much"));
    TEST_EQUAL(Departures(Choose({detour(0), straight(15)}, kind)), both, ());
  }
}

UNIT_TEST(JourneyChoice_BeatenOnlyByWhatIsInTime)
{
  auto const costly = MakeJourney(Sec(8, 0), Sec(9, 0), {{"1"}, {"1-CD"}, {"2"}, {"2-CD"}});
  auto const isKept = [&](Journey const & other)
  {
    return base::AnyOf(Choose({costly, other}),
                       [&](Journey const & j) { return j.m_rides.size() == costly.m_rides.size(); });
  };
  TEST(!isKept(MakeJourney(Sec(8, 1), Sec(9, 0), {{"1"}}, 300)), ());
  TEST(!isKept(MakeJourney(Sec(8, 0), Sec(8, 59), {{"1"}}, 300)), ());
  TEST(isKept(MakeJourney(Sec(8, 1), Sec(9, 0) + 1, {{"1"}}, 300)), ("It arrives first"));
  TEST(isKept(MakeJourney(Sec(8, 0) - 1, Sec(8, 10), {{"1"}}, 300)), ("It leaves last"));
}

UNIT_TEST(JourneyChoice_TheBestTimeIsNeverBeaten)
{
  // Cheap ones all around the costly one that arrives first, or leaves last.
  std::vector<Ride> const costly{{"1"}, {"1-CD"}, {"2"}, {"2-CD"}};
  auto const chosen =
      Choose({MakeJourney(Sec(8, 0), Sec(9, 0), costly, 1800), MakeJourney(Sec(8, 40), Sec(9, 1), {{"1"}}),
              MakeJourney(Sec(8, 45), Sec(9, 2), {{"2"}}), MakeJourney(Sec(8, 50), Sec(9, 3), {kOtherLine})});
  TEST_EQUAL(Departures(chosen), Times({Sec(8, 0), Sec(8, 40), Sec(8, 45)}), ());
  auto const arriveBy =
      Choose({MakeJourney(Sec(8, 0), Sec(9, 0), costly, 1800), MakeJourney(Sec(7, 59), Sec(8, 10), {{"1"}}),
              MakeJourney(Sec(7, 58), Sec(8, 9), {{"2"}}), MakeJourney(Sec(7, 57), Sec(8, 8), {kOtherLine})},
             Kind::ArriveBy);
  TEST_EQUAL(Departures(arriveBy), Times({Sec(7, 58), Sec(7, 59), Sec(8, 0)}), ());
}

UNIT_TEST(JourneyChoice_LeaveOutDominatedKeepsTheBeaten)
{
  std::vector const journeys{MakeJourney(Sec(13, 58), Sec(14, 22), {{"1"}, {"2"}}, 360),
                             MakeJourney(Sec(13, 55), Sec(14, 28), {{"1"}, {"1-later"}, {"2"}}, 300),
                             MakeJourney(Sec(13, 54), Sec(14, 28), {{"1"}, {"1-later"}, {"2"}}, 300)};
  TEST_EQUAL(Departures(LeaveOutDominated(journeys)), Times({Sec(13, 55), Sec(13, 58)}), ());
  TEST(LeaveOutDominated({}).empty(), ());
}

UNIT_TEST(JourneyChoice_KeepsTheFirstOfEqualOnes)
{
  // The walks differ, but not once in whole minutes.
  auto const a = MakeJourney(Sec(8, 0), Sec(8, 30), {{"1"}}, 300);
  auto const b = MakeJourney(Sec(8, 0), Sec(8, 30), {{"2"}}, 241);
  auto const walkSec = [](std::vector<Journey> const & journeys)
  {
    TEST_EQUAL(journeys.size(), 1, ());
    return journeys[0].m_walks[0].m_sec;
  };
  TEST_EQUAL(walkSec(Choose({a, b})), 300, ());
  TEST_EQUAL(walkSec(Choose({b, a})), 241, ());
}

UNIT_TEST(JourneyChoice_EarliestArrivalIsAlwaysThere)
{
  auto const chosen = Choose({MakeJourney(Sec(8, 1), Sec(8, 25), {{"1"}}), MakeJourney(Sec(8, 2), Sec(8, 26), {{"2"}}),
                              MakeJourney(Sec(8, 3), Sec(8, 27), {kOtherLine}),
                              MakeJourney(Sec(8, 0), Sec(8, 24), {{"1"}, {"2-CD"}, {"2"}}, 1800)});
  TEST_EQUAL(Departures(chosen), Times({Sec(8, 0), Sec(8, 1), Sec(8, 2)}), ());
}

UNIT_TEST(JourneyChoice_LatestDepartureIsAlwaysThere)
{
  auto const chosen = Choose({MakeJourney(Sec(8, 1), Sec(8, 25), {{"1"}}), MakeJourney(Sec(8, 2), Sec(8, 26), {{"2"}}),
                              MakeJourney(Sec(8, 3), Sec(8, 27), {kOtherLine}),
                              MakeJourney(Sec(8, 4), Sec(8, 28), {{"1"}, {"2-CD"}, {"2"}}, 1800)},
                             Kind::ArriveBy);
  TEST_EQUAL(Departures(chosen), Times({Sec(8, 2), Sec(8, 3), Sec(8, 4)}), ());
}

UNIT_TEST(JourneyChoice_DirectBeatsATransferThatArrivesFourMinutesBefore)
{
  auto const chosen =
      Choose({MakeJourney(Sec(8, 0), Sec(8, 20), {{"1"}}), MakeJourney(Sec(8, 10), Sec(8, 30), {{"1"}, {"1-CD"}}),
              MakeJourney(Sec(8, 12), Sec(8, 34), {{"2"}})},
             Kind::DepartAt, 2);
  TEST_EQUAL(Departures(chosen), Times({Sec(8, 0), Sec(8, 12)}), ());
}

// A journey with |rides| and |walkSec| is worth a direct one without walk that is |penaltySec| slower.
void TestPenalty(std::vector<Ride> const & rides, uint32_t walkSec, uint32_t penaltySec)
{
  auto const second = [](std::vector<Journey> const & candidates, Kind kind)
  {
    auto const chosen = Choose(candidates, kind, 2);
    TEST_EQUAL(chosen.size(), 2, ());
    return Departures(chosen);
  };
  for (bool const isWorthMore : {false, true})
  {
    uint32_t const slowerSec = isWorthMore ? penaltySec + 1 : penaltySec - 1;

    TEST_EQUAL(second({MakeJourney(Sec(8, 0), Sec(8, 20), {{"1"}}), MakeJourney(Sec(8, 10), Sec(8, 30), rides, walkSec),
                       MakeJourney(Sec(8, 12), Sec(8, 30) + slowerSec, {{"2"}})},
                      Kind::DepartAt),
               Times({Sec(8, 0), isWorthMore ? Sec(8, 10) : Sec(8, 12)}), (rides.size(), walkSec));

    uint32_t const directDepartureSec = Sec(8, 30) - slowerSec;
    TEST_EQUAL(
        second({MakeJourney(Sec(8, 40), Sec(8, 59), {{"1"}}), MakeJourney(Sec(8, 30), Sec(8, 50), rides, walkSec),
                MakeJourney(directDepartureSec, Sec(8, 48), {{"2"}})},
               Kind::ArriveBy),
        Times({isWorthMore ? Sec(8, 30) : directDepartureSec, Sec(8, 40)}), (rides.size(), walkSec));
  }
}

UNIT_TEST(JourneyChoice_Penalties)
{
  TestPenalty({kOtherLine}, 600, 0);
  TestPenalty({kOtherLine}, 601, 60);
  TestPenalty({kOtherLine}, 14 * 60, 240);
  TestPenalty({{"1"}, {"1-CD"}}, 0, 300);
  TestPenalty({{"1"}, {"1-CD"}, {"2"}}, 14 * 60, 840);
}

UNIT_TEST(JourneyChoice_WithoutRide)
{
  TestPenalty({}, 0, 0);
  TEST_EQUAL(Choose({MakeJourney(Sec(8, 0), Sec(8, 25), {}, 1500)}).size(), 1, ());
}

UNIT_TEST(JourneyChoice_BestOfThoseThatArriveFirst)
{
  auto const first = [](std::vector<Journey> const & candidates, Kind kind)
  { return Choose(candidates, kind, 1).at(0); };
  auto const direct = MakeJourney(Sec(8, 0), Sec(8, 30), {{"1"}});
  TEST_EQUAL(first({MakeJourney(Sec(8, 1), Sec(8, 30), {{"2"}, {"2-CD"}}), direct}, Kind::DepartAt).m_rides.size(), 1,
             ());
  TEST_EQUAL(first({MakeJourney(Sec(8, 0), Sec(8, 29), {{"2"}, {"2-CD"}}), direct}, Kind::ArriveBy).m_rides.size(), 1,
             ());
  // As good as the direct one, since ten minutes of walk cost nothing, but shorter.
  TEST_EQUAL(first({direct, MakeJourney(Sec(8, 1), Sec(8, 30), {{"2"}}, 300)}, Kind::DepartAt).WalkMinutes(), 5, ());
  TEST_EQUAL(first({direct, MakeJourney(Sec(8, 0), Sec(8, 29), {{"2"}}, 300)}, Kind::ArriveBy).WalkMinutes(), 5, ());
}

UNIT_TEST(JourneyChoice_DifferentProposalsFirst)
{
  auto const chosen =
      Choose({MakeJourney(Sec(8, 0), Sec(8, 10), {{"1"}}), MakeJourney(Sec(8, 5), Sec(8, 15), {{"1-later"}}),
              MakeJourney(Sec(8, 10), Sec(8, 20), {{"1"}}), MakeJourney(Sec(8, 15), Sec(8, 25), {{"1"}}),
              MakeJourney(Sec(8, 20), Sec(8, 30), {{"2"}}), MakeJourney(Sec(8, 25), Sec(8, 35), {{"1-CD"}, {"2-CD"}})});
  TEST_EQUAL(Departures(chosen), Times({Sec(8, 0), Sec(8, 20), Sec(8, 25)}), ());
}

UNIT_TEST(JourneyChoice_SeveralDeparturesOfTheOnlyProposal)
{
  std::vector const candidates{
      MakeJourney(Sec(8, 0), Sec(8, 10), {{"1"}}), MakeJourney(Sec(8, 5), Sec(8, 15), {{"1-later"}}),
      MakeJourney(Sec(8, 10), Sec(8, 20), {{"1"}}), MakeJourney(Sec(8, 15), Sec(8, 25), {{"1"}})};
  TEST_EQUAL(Departures(Choose(candidates)), Times({Sec(8, 0), Sec(8, 5), Sec(8, 10)}), ());
  TEST_EQUAL(Departures(Choose(candidates, Kind::ArriveBy)), Times({Sec(8, 5), Sec(8, 10), Sec(8, 15)}), ());
  TEST_EQUAL(Choose(candidates, Kind::DepartAt, 10).size(), 4, ());
}

UNIT_TEST(JourneyChoice_FurtherDeparturesFillThePlacesLeft)
{
  auto const chosen =
      Choose({MakeJourney(Sec(8, 0), Sec(8, 10), {{"1"}}), MakeJourney(Sec(8, 5), Sec(8, 15), {{"1-later"}}),
              MakeJourney(Sec(8, 10), Sec(8, 20), {{"1"}}), MakeJourney(Sec(8, 20), Sec(8, 40), {{"2"}})});
  TEST_EQUAL(Departures(chosen), Times({Sec(8, 0), Sec(8, 5), Sec(8, 20)}), ());
}

// Another line hours later says less than the next departures.
UNIT_TEST(JourneyChoice_OtherLinesWithinHalfAnHour)
{
  auto const secondDeparture = [](uint32_t otherSec)
  {
    auto const chosen =
        Choose({MakeJourney(Sec(8, 0), Sec(8, 10), {{"1"}}), MakeJourney(Sec(8, 5), Sec(8, 15), {{"1-later"}}),
                MakeJourney(otherSec, otherSec + 600, {{"2"}})},
               Kind::DepartAt, 2);
    return Departures(chosen).at(1);
  };
  TEST_EQUAL(secondDeparture(Sec(8, 30)), Sec(8, 30), ());
  TEST_EQUAL(secondDeparture(Sec(8, 30, 1)), Sec(8, 5), ());

  auto const firstDeparture = [](uint32_t otherSec)
  {
    auto const chosen =
        Choose({MakeJourney(Sec(9, 0), Sec(9, 10), {{"1"}}), MakeJourney(Sec(8, 55), Sec(9, 5), {{"1-later"}}),
                MakeJourney(otherSec, otherSec + 600, {{"2"}})},
               Kind::ArriveBy, 2);
    return Departures(chosen).at(0);
  };
  TEST_EQUAL(firstDeparture(Sec(8, 30)), Sec(8, 30), ());
  TEST_EQUAL(firstDeparture(Sec(8, 29, 59)), Sec(8, 55), ());
}

// Counted from the best of those that are no last resort.
UNIT_TEST(JourneyChoice_OtherLinesNextToALastResort)
{
  std::vector<JourneySource> const sources{{"first", &Network()}, {"second", &Network()}};
  auto const chosen =
      ChooseJourneys({MakeJourney(Sec(1, 0), Sec(6, 0), {{"1-CD"}}), MakeJourney(Sec(8, 0), Sec(8, 10), {{"1"}}),
                      MakeJourney(Sec(8, 5), Sec(8, 15), {{"1-later"}}), MakeJourney(Sec(8, 20), Sec(8, 30), {{"2"}})},
                     Kind::DepartAt, sources, 3,
                     [](Journey const & journey) { return journey.m_arrivalUtc - journey.m_departureUtc > 7200; });
  TEST_EQUAL(Departures(chosen), Times({Sec(1, 0), Sec(8, 0), Sec(8, 20)}), ());
}

UNIT_TEST(JourneyChoice_WhatMakesAProposal)
{
  // Whether a journey with |rides| is another proposal than one with |base|, or gives way to a third one.
  auto const isOther = [](std::vector<Ride> const & base, std::vector<Ride> const & rides)
  {
    auto const chosen = Choose({MakeJourney(Sec(8, 0), Sec(8, 10), base), MakeJourney(Sec(8, 5), Sec(8, 15), rides),
                                MakeJourney(Sec(8, 10), Sec(8, 20), {{"2"}, {"1"}, {"2"}})},
                               Kind::DepartAt, 2);
    TEST_EQUAL(chosen.size(), 2, ());
    return Departures(chosen)[1] == Sec(8, 5);
  };
  TEST(!isOther({{"1"}}, {{"1-later"}}), ());
  TEST(!isOther({{"1"}}, {{"1-long"}}), ("Another pattern of the line"));
  TEST(isOther({{"1"}}, {{"2"}}), ("Another line on the same pattern"));
  TEST(isOther({{"1"}}, {{"1", 0, 1, 1}}), ("Another network"));
  TEST(!isOther({{"1-long", 0, 2}}, {{"1-long", 1, 2}}), ("Another stop to board"));
  TEST(!isOther({{"1-long", 0, 1}}, {{"1-long", 0, 2}}), ("Another stop to alight"));
  TEST(isOther({{"1"}}, {{"1"}, {"1-CD"}}), ("One more ride"));
  TEST(!isOther({{"1"}, {"2-CD"}}, {{"1-later"}, {"2-CD"}}), ());
  TEST(isOther({{"1"}, {"1-CD"}}, {{"1"}, {"2-CD"}}), ("Another second line"));
}

// One trip, from and to three stops of its line. The best mark first.
std::vector<Journey> const & OneTripThreeTimes()
{
  static std::vector const journeys{MakeJourney(Sec(8, 0), Sec(8, 20), {{"1-long", 0, 1}}, 600),
                                    MakeJourney(Sec(7, 59), Sec(8, 21), {{"1-long", 0, 2}}, 300),
                                    MakeJourney(Sec(8, 2), Sec(8, 22), {{"1-long", 1, 2}}, 600)};
  return journeys;
}

std::vector<Journey> WithOneTripThreeTimes(std::vector<Journey> others)
{
  others.insert(others.end(), OneTripThreeTimes().begin(), OneTripThreeTimes().end());
  return others;
}

UNIT_TEST(JourneyChoice_NeighbouringStopsAreOneProposal)
{
  auto const candidates = WithOneTripThreeTimes(
      {MakeJourney(Sec(8, 20), Sec(8, 40), {{"2"}}), MakeJourney(Sec(8, 25), Sec(8, 45), {{"1-CD"}, {"2-CD"}})});
  TEST_EQUAL(Departures(Choose(candidates)), Times({Sec(8, 0), Sec(8, 20), Sec(8, 25)}), ());
}

UNIT_TEST(JourneyChoice_OtherTripsBeforeNeighbouringStops)
{
  TEST_EQUAL(Departures(Choose(WithOneTripThreeTimes({MakeJourney(Sec(8, 25), Sec(8, 45), {{"1"}}),
                                                      MakeJourney(Sec(8, 30), Sec(8, 50), {{"1-later"}}),
                                                      MakeJourney(Sec(8, 40), Sec(9, 0), {{"1-later"}})}))),
             Times({Sec(8, 0), Sec(8, 25), Sec(8, 30)}), ());
  // "1-later" from two stops: the second time is no other trip any more.
  TEST_EQUAL(Departures(Choose(WithOneTripThreeTimes({MakeJourney(Sec(8, 25), Sec(8, 45), {{"1-later"}}),
                                                      MakeJourney(Sec(8, 26), Sec(8, 46), {{"1-later"}}),
                                                      MakeJourney(Sec(8, 40), Sec(9, 0), {{"1"}})}))),
             Times({Sec(8, 0), Sec(8, 25), Sec(8, 40)}), ());
  TEST_EQUAL(Departures(Choose(WithOneTripThreeTimes({MakeJourney(Sec(8, 25), Sec(8, 45), {{"1"}})}))),
             Times({Sec(7, 59), Sec(8, 0), Sec(8, 25)}), ("The neighbouring stop with the best mark"));
}

UNIT_TEST(JourneyChoice_NeighbouringStopsOfTheOnlyTrip)
{
  TEST_EQUAL(Departures(Choose(OneTripThreeTimes())), Times({Sec(7, 59), Sec(8, 0), Sec(8, 2)}), ());
}

UNIT_TEST(JourneyChoice_WhatMakesOtherTrips)
{
  // Whether a journey with |rides| comes before one on the trips of |base|, which has a better mark.
  auto const isOther = [](std::vector<JourneyRide> const & base, std::vector<JourneyRide> const & rides)
  {
    auto const make = [](uint32_t minute, std::vector<JourneyRide> const & rides)
    {
      auto journey = MakeJourney(Sec(8, minute), Sec(8, minute + 10), {});
      journey.m_rides = rides;
      journey.m_walks.resize(rides.size() + 1);
      return journey;
    };
    auto const chosen = Choose({make(0, base), make(5, base), make(10, rides)}, Kind::DepartAt, 2);
    TEST_EQUAL(chosen.size(), 2, ());
    return Departures(chosen)[1] == Sec(8, 10);
  };
  auto const first = MakeRide({"1"}), second = MakeRide({"2-CD"});
  auto tomorrow = first;
  tomorrow.m_serviceDate = Date{2026, 12, 16};
  TEST(isOther({first}, {MakeRide({"1-later"})}), ());
  TEST(isOther({first}, {MakeRide({"1-long"})}), ("The first of another pattern"));
  TEST(isOther({first}, {tomorrow}), ());
  TEST(isOther({first, second}, {tomorrow, second}), ("One of the two is enough"));
  TEST(isOther({second, first}, {second, tomorrow}), ("One of the two is enough"));
  TEST(!isOther({MakeRide({"1-long", 0, 1})}, {MakeRide({"1-long", 1, 2})}), ());
}

// The ones that arrive at a full minute and an odd second are the last resorts.
std::vector<Journey> ChooseWithLastResorts(std::vector<Journey> candidates, size_t count = 3)
{
  std::vector<JourneySource> const sources{{"first", &Network()}, {"second", &Network()}};
  return ChooseJourneys(std::move(candidates), Kind::DepartAt, sources, count,
                        [](Journey const & journey) { return journey.m_arrivalUtc % 2 == 1; });
}

UNIT_TEST(JourneyChoice_LastResorts)
{
  std::vector<Ride> const line1{{"1"}}, line2{{"2"}}, lines11{{"1"}, {"1-CD"}}, lines12{{"1"}, {"2-CD"}};
  // By how much each walks, so that none is better than another.
  auto const good = [](uint32_t i, std::vector<Ride> const & rides)
  { return MakeJourney(Sec(8, 0), Sec(9, i), rides, 600 - 60 * i); };
  auto const last = [](uint32_t i, std::vector<Ride> const & rides)
  { return MakeJourney(Sec(8, 0, 1), Sec(9, i, 1), rides, 600 - 60 * i); };
  auto const arrivals = [](std::vector<Journey> const & candidates, size_t count = 3)
  {
    auto times = Arrivals(ChooseWithLastResorts(candidates, count));
    std::ranges::sort(times);
    return times;
  };

  // The places left go to other lines first, those of the others included.
  TEST_EQUAL(arrivals({good(0, line1), last(1, line1), last(2, line2), last(3, {kOtherLine})}),
             Times({Sec(9, 0), Sec(9, 2, 1), Sec(9, 3, 1)}), ());
  TEST_EQUAL(arrivals({good(0, line1), last(1, line1), last(2, line2), last(3, line2)}),
             Times({Sec(9, 0), Sec(9, 1, 1), Sec(9, 2, 1)}), ("Then by rank"));
  TEST_EQUAL(arrivals({good(0, line1), last(1, line2), good(2, line1), good(3, line1)}),
             Times({Sec(9, 0), Sec(9, 2), Sec(9, 3)}), ("No place left"));

  // Unless they arrive before all the others, one of which has a place all the same.
  std::vector<Journey> const allNight{last(0, line1), last(1, line2), last(2, {kOtherLine}), good(3, line1),
                                      good(4, line2)};
  TEST_EQUAL(arrivals(allNight), Times({Sec(9, 0, 1), Sec(9, 1, 1), Sec(9, 3)}), ());
  TEST_EQUAL(arrivals(allNight, 2), Times({Sec(9, 0, 1), Sec(9, 3)}), ());
  TEST_EQUAL(arrivals(allNight, 1), Times({Sec(9, 0, 1)}), ("The one that arrives first is always there"));
  TEST_EQUAL(arrivals({last(0, line1), last(1, line2), good(2, line2), good(3, {kOtherLine})}),
             Times({Sec(9, 0, 1), Sec(9, 2), Sec(9, 3)}), ("The place left knows both"));
  TEST_EQUAL(arrivals({last(0, line1), last(1, line2)}), Times({Sec(9, 0, 1), Sec(9, 1, 1)}), ("Nothing else"));
}

UNIT_TEST(JourneyChoice_LastResortsAreBeatenTheSameWay)
{
  std::vector<Ride> const twoRides{{"1"}, {"1-CD"}};
  auto const departures = [](std::vector<Journey> const & candidates)
  { return Departures(ChooseWithLastResorts(candidates)); };
  Times const one{Sec(8, 10)};
  TEST_EQUAL(
      departures({MakeJourney(Sec(8, 0), Sec(9, 0, 1), twoRides), MakeJourney(Sec(8, 10), Sec(9, 0), {{"1"}}, 600)}),
      one, ());
  TEST_EQUAL(
      departures({MakeJourney(Sec(8, 0), Sec(9, 0), twoRides), MakeJourney(Sec(8, 10), Sec(8, 59, 1), {{"1"}}, 600)}),
      one, ());
}

UNIT_TEST(JourneyChoice_Next)
{
  auto const next = [](std::vector<Journey> candidates, Kind kind = Kind::DepartAt, size_t count = 3)
  {
    return Departures(ChooseNextJourneys(std::move(candidates), kind, count, count,
                                         [](Journey const & journey) { return journey.m_arrivalUtc % 2 == 1; }));
  };
  TEST(next({}).empty(), ());

  // One that leaves first arrives last, with the least walking. All are on the same line but the last one.
  std::vector<Journey> candidates{
      MakeJourney(Sec(8, 4), Sec(8, 26), {{"1-later"}}, 1200), MakeJourney(Sec(8, 0), Sec(8, 30), {{"1"}}),
      MakeJourney(Sec(8, 2), Sec(8, 28), {{"1-CD"}}, 600), MakeJourney(Sec(8, 6), Sec(8, 50), {{"2"}}, 1200)};
  TEST_EQUAL(next(candidates), Times({Sec(8, 0), Sec(8, 2), Sec(8, 4)}), ());
  TEST_EQUAL(next(candidates, Kind::DepartAt, 2), Times({Sec(8, 0), Sec(8, 2)}), ());
  TEST_EQUAL(next(candidates, Kind::DepartAt, 0), Times(), ());
  TEST_EQUAL(next(candidates, Kind::ArriveBy), Times({Sec(8, 0), Sec(8, 2), Sec(8, 6)}), ("the latest arrivals"));
  TEST_EQUAL(next(candidates, Kind::DepartAt, 4), Times({Sec(8, 0), Sec(8, 2), Sec(8, 4), Sec(8, 6)}), ());

  // Worse than the one of 08:04.
  candidates.push_back(MakeJourney(Sec(8, 1), Sec(8, 27), {{"2-CD"}}, 1200));
  TEST_EQUAL(next(candidates), Times({Sec(8, 0), Sec(8, 2), Sec(8, 4)}), ("beaten"));

  candidates.back() = MakeJourney(Sec(7, 50), Sec(8, 25, 1), {{"2-CD"}});
  for (auto const kind : {Kind::DepartAt, Kind::ArriveBy})
  {
    TEST(!base::IsExist(next(candidates, kind), Sec(7, 50)), ("a last resort"));
    TEST_EQUAL(next(candidates, kind, 5).size(), 5, ());
  }

  auto const isLastResort = [](Journey const & journey) { return journey.m_arrivalUtc % 2 == 1; };
  auto const count = [&](size_t minCount, size_t maxCount)
  { return ChooseNextJourneys(candidates, Kind::DepartAt, minCount, maxCount, isLastResort).size(); };
  TEST_EQUAL(count(3, 6), 4, ("the last resort is not needed"));
  TEST_EQUAL(count(5, 6), 5, ());
  TEST_EQUAL(count(2, 3), 3, ());

  // Getting off later on the same trip saves a walk of 20 minutes, for 10 minutes more.
  std::vector<Journey> const sameTrip{MakeJourney(Sec(8, 0), Sec(8, 30), {{"1-long", 0, 1}}, 1800),
                                      MakeJourney(Sec(8, 0), Sec(8, 40), {{"1-long", 0, 2}}, 600),
                                      MakeJourney(Sec(8, 10), Sec(8, 50), {{"2"}})};
  auto const chosen = ChooseNextJourneys(sameTrip, Kind::DepartAt, 3, 3);
  TEST_EQUAL(Arrivals(chosen), Times({Sec(8, 40), Sec(8, 50)}), ("the best one"));
}

UNIT_TEST(JourneyChoice_SortedByDepartureThenArrival)
{
  // The best one comes first in the input and last in the result.
  auto chosen = Choose({MakeJourney(Sec(8, 10), Sec(8, 30), {{"1"}}, 600), MakeJourney(Sec(8, 9), Sec(8, 31), {{"2"}}),
                        MakeJourney(Sec(8, 8), Sec(8, 32), {})});
  TEST_EQUAL(Departures(chosen), Times({Sec(8, 8), Sec(8, 9), Sec(8, 10)}), ());

  chosen = Choose({MakeJourney(Sec(8, 0), Sec(8, 25), {{"1"}}), MakeJourney(Sec(8, 0), Sec(8, 20), {{"2"}, {"2-CD"}})},
                  Kind::ArriveBy);
  TEST_EQUAL(Arrivals(chosen), Times({Sec(8, 20), Sec(8, 25)}), ());
}
}  // namespace journey_choice_tests

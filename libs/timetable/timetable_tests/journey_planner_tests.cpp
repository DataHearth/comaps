#include "testing/testing.hpp"

#include "timetable/journey_check.hpp"
#include "timetable/journey_planner.hpp"
#include "timetable/timetable_tests_support/fake_walk_router.hpp"
#include "timetable/timetable_tests_support/journey_network.hpp"

#include "geometry/latlon.hpp"

#include "base/cancellable.hpp"
#include "base/stl_helpers.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace journey_planner_tests
{
using namespace timetable;
using namespace timetable::tests_support;

using Kind = JourneyTime::Kind;
using Status = PlanResult::Status;
using Ids = std::vector<std::string>;

Date constexpr kMonday{2026, 12, 14};
Date constexpr kTuesday{2026, 12, 15};

// The point |sec| to the north of |from| at 5 km/h, to the south when negative.
ms::LatLon Away(ms::LatLon const & from, int32_t sec)
{
  double constexpr kMetersPerDegree = 111317.1;
  // Half a second less, as times are rounded up.
  double const exactSec = sec > 0 ? sec - 0.5 : sec + 0.5;
  return {from.m_lat + exactSec * kWalkMetersPerSec / kMetersPerDegree, from.m_lon};
}

// The stops of JourneyStop: 11 km from A to B and from C to D, 80 m from B to C.
ms::LatLon constexpr kPosA{43.5, 1.44}, kPosB{43.6, 1.44}, kPosC{43.6, 1.441}, kPosD{43.7, 1.441};
// From B to C, 76 s with the detour of the estimate.
uint32_t constexpr kCrowSecBC = 59;

TimetableBuilder FarStops()
{
  auto b = EmptyJourneyNetwork();
  b.AddStop({"A", "A", kPosA});
  b.AddStop({"B", "B", kPosB});
  b.AddStop({"C", "C", kPosC});
  b.AddStop({"D", "D", kPosD});
  return b;
}

// A to B at 08:00, then C to D at each of |departures|, in 10 minutes.
Timetable TwoLines(std::vector<uint32_t> const & departures)
{
  auto b = FarStops();
  AddRide(b, "1", 0, kStopA, kStopB, Sec(8, 0), Sec(8, 10));
  for (uint32_t const sec : departures)
    AddRide(b, "2-" + std::to_string(sec / 60 % 60), 1, kStopC, kStopD, sec, sec + 600);
  return b.Build();
}

// Straight from A to D in 20 minutes, at each of |departures|.
Timetable Direct(std::vector<uint32_t> const & departures)
{
  auto b = FarStops();
  for (uint32_t const sec : departures)
    AddRide(b, std::to_string(sec / 60), 0, kStopA, kStopD, sec, sec + 1200);
  return b.Build();
}

struct World
{
  std::vector<Timetable> m_timetables;
  ms::LatLon m_start = Away(kPosA, -120), m_destination = Away(kPosD, 180);
  std::vector<ms::LatLon> m_vias;
  Kind m_kind = Kind::DepartAt;
  int64_t m_utc = JourneyUtc(kTuesday, Sec(7, 0));
  bool m_inOrder = false;
  UtcOffsetFn m_offset = JourneyOffset;
  FakeWalkRouter m_walk;
  base::Cancellable m_cancellable;

  explicit World(Timetable tt) { m_timetables.push_back(std::move(tt)); }

  PlanResult Plan()
  {
    std::vector<Timetable const *> timetables;
    std::vector<StopLocator> locators;
    for (auto const & tt : m_timetables)
    {
      timetables.push_back(&tt);
      locators.emplace_back(tt);
    }
    std::vector<PlanNetwork> networks;
    for (size_t i = 0; i < m_timetables.size(); ++i)
      networks.push_back({{"id" + std::to_string(i), timetables[i]}, &locators[i], "name" + std::to_string(i)});
    PlanRequest request{{m_start}, {m_kind, m_utc}, m_inOrder};
    request.m_points.insert(request.m_points.end(), m_vias.begin(), m_vias.end());
    request.m_points.push_back(m_destination);

    m_walk.m_walkTimesCalls.clear();
    m_walk.m_routeCalls.clear();
    m_walk.m_routeLimits.clear();
    StopLinks const links(timetables);
    auto const result = PlanJourneys(request, networks, links, m_walk, m_offset, m_cancellable);
    TestSound(result);
    if (!m_cancellable.IsCancelled())
    {
      auto const stops = CheckStopsNearEnds(request, networks, links, JourneyOffset);
      TEST_EQUAL(stops.m_hasStopsNearEnds, result.m_hasStopsNearEnds, ());
      TEST_EQUAL(stops.m_expired.size(), result.m_expired.size(), ());
    }
    std::vector<JourneySource> sources;
    for (auto const & network : networks)
      sources.push_back(network.m_source);
    for (Journey journey : result.m_journeys)
    {
      auto const times = TimesOf(journey);
      TEST_EQUAL(RecheckJourney(journey, sources, links, {}), JourneyBreak::None, ());
      TEST_EQUAL(TimesOf(journey), times, ());
    }
    return result;
  }

  // What follows |result|, as TransitJourneys::ShowNext() asks for it.
  PlanResult PlanNext(PlanResult const & result)
  {
    m_inOrder = true;
    if (result.m_leftOutUtc)
      m_utc = *result.m_leftOutUtc;
    else if (m_kind == Kind::ArriveBy)
      m_utc = std::ranges::min(result.m_journeys, {}, &Journey::m_arrivalUtc).m_arrivalUtc - 1;
    else
      m_utc = std::ranges::max(result.m_journeys, {}, &Journey::m_departureUtc).m_departureUtc + 1;
    return Plan();
  }

  std::string TripId(JourneyRide const & ride) const
  {
    Timetable const & tt = m_timetables[ride.m_network];
    return std::string(tt.TripId(tt.TripsOf(ride.m_pattern)[ride.m_tripInPattern]));
  }

  Ids TripIds(Journey const & journey) const
  {
    Ids ids;
    for (auto const & ride : journey.m_rides)
      ids.push_back(TripId(ride));
    return ids;
  }

  // The first ride of each journey.
  Ids FirstTripIds(PlanResult const & result) const
  {
    Ids ids;
    for (auto const & journey : result.m_journeys)
      ids.push_back(TripId(journey.m_rides.front()));
    return ids;
  }

private:
  // What holds for every plan.
  void TestSound(PlanResult const & result) const
  {
    TEST_LESS_OR_EQUAL(result.m_journeys.size(), m_inOrder ? 6 : 3, ());
    TEST_EQUAL(result.m_status == Status::Ok, !result.m_journeys.empty() || result.m_walkOnly.has_value(), ());
    TEST(std::ranges::is_sorted(result.m_journeys, {}, &Journey::m_departureUtc), ());
    for (Journey const & journey : result.m_journeys)
    {
      auto const & rides = journey.m_rides;
      TEST(!rides.empty(), ());
      TEST_EQUAL(journey.m_walks.size(), rides.size() + 1, ());
      TEST_EQUAL(journey.m_departureUtc, rides.front().m_departureUtc - 60 - journey.m_walks.front().m_sec, ());
      TEST_EQUAL(journey.m_arrivalUtc, rides.back().m_arrivalUtc + journey.m_walks.back().m_sec, ());
      for (size_t i = 1; i < rides.size(); ++i)
        TEST_LESS_OR_EQUAL(rides[i - 1].m_arrivalUtc + journey.m_walks[i].m_sec, rides[i].m_departureUtc, ());
      if (m_kind == Kind::DepartAt)
        TEST_GREATER_OR_EQUAL(journey.m_departureUtc, m_utc, ());
      else
        TEST_LESS_OR_EQUAL(journey.m_arrivalUtc, m_utc, ());
    }
    std::map<FakeWalkRouter::Way, uint32_t> limits;
    for (size_t i = 0; i < m_walk.m_routeCalls.size(); ++i)
    {
      auto & limit = limits[m_walk.m_routeCalls[i]];
      TEST_LESS(limit, m_walk.m_routeLimits[i], ("The same way was asked twice"));
      limit = m_walk.m_routeLimits[i];
    }
  }
};

UNIT_TEST(JourneyPlanner_Direct)
{
  World world(Direct({Sec(8, 0)}));
  auto const result = world.Plan();
  TEST_EQUAL(result.m_status, Status::Ok, ());
  TEST_EQUAL(result.m_journeys.size(), 1, ());
  TEST(!result.m_walkOnly, ());
  TEST(result.m_expired.empty(), ());

  Journey const & journey = result.m_journeys[0];
  TEST_EQUAL(journey.m_departureUtc, JourneyUtc(kTuesday, Sec(7, 57)), ());
  TEST_EQUAL(journey.m_arrivalUtc, JourneyUtc(kTuesday, Sec(8, 23)), ());
  JourneyWalk const & access = journey.m_walks.front();
  TEST_EQUAL(access.m_sec, 120, ());
  TEST(!access.m_estimated, ());
  TEST_EQUAL(access.m_path, std::vector({world.m_start, kPosA}), ());
  TEST_ALMOST_EQUAL_ABS(access.m_distanceM, 166.0, 1.0, ());
  JourneyWalk const & egress = journey.m_walks.back();
  TEST_EQUAL(egress.m_sec, 180, ());
  TEST(!egress.m_estimated, ());
  TEST_EQUAL(egress.m_path, std::vector({kPosD, world.m_destination}), ());
}

UNIT_TEST(JourneyPlanner_AccessLimits)
{
  World world(Direct({Sec(8, 0)}));
  world.m_start = Away(kPosA, -18 * 60);
  TEST_EQUAL(world.Plan().m_journeys.size(), 1, ());
  TEST_EQUAL(world.m_walk.m_walkTimesCalls, std::vector<uint32_t>({1200, 1200}), ());

  // A stop that looks near, but is not within 20 minutes on foot.
  world.m_walk.m_walkTimes[{world.m_start, kPosA}] = 25 * 60;
  world.m_walk.m_routes[{world.m_start, kPosA}] = 25 * 60;
  auto result = world.Plan();
  TEST_EQUAL(result.m_journeys.size(), 1, ());
  TEST_EQUAL(result.m_journeys[0].m_departureUtc, JourneyUtc(kTuesday, Sec(7, 34)), ());
  TEST_EQUAL(world.m_walk.m_walkTimesCalls, std::vector<uint32_t>({1200, 2400, 1200}), ());

  world.m_walk.m_walkTimes[{world.m_start, kPosA}] = 41 * 60;
  result = world.Plan();
  TEST_EQUAL(result.m_status, Status::NoTimetable, ());
  TEST(result.m_hasStopsNearEnds, ("the streets do not count"));

  world.m_start = Away(kPosA, -25 * 60);
  TEST_EQUAL(world.Plan().m_journeys.size(), 1, ());
}

UNIT_TEST(JourneyPlanner_NoStopNear)
{
  World world(Direct({Sec(8, 0)}));
  auto const isNoTimetable = [&]
  {
    auto const result = world.Plan();
    bool const isCrowFlies = result.m_status == Status::NoTimetable && !result.m_hasStopsNearEnds;
    return isCrowFlies && world.m_walk.m_walkTimesCalls.empty() && world.m_walk.m_routeCalls.empty();
  };
  world.m_start = Away(kPosA, -45 * 60);
  TEST(isNoTimetable(), ());
  std::swap(world.m_start, world.m_destination);
  TEST(isNoTimetable(), ());

  world.m_timetables.clear();
  TEST(isNoTimetable(), ());
  world.m_start = kPosA;
  world.m_destination = kPosD;
  world.m_timetables.push_back(FarStops().Build());
  TEST(isNoTimetable(), ("No trip at all"));
  TEST(world.Plan().m_expired.empty(), ());
  auto b = FarStops();
  AddRide(b, "", 0, kStopA, kStopB, Sec(8, 0), Sec(8, 10));
  world.m_timetables[0] = b.Build();
  TEST(isNoTimetable(), ("Nothing calls at D"));
}

UNIT_TEST(JourneyPlanner_LongerTransferTakesTheNextTrip)
{
  World world(TwoLines({Sec(8, 12), Sec(8, 13), Sec(8, 15)}));
  auto result = world.Plan();
  TEST_EQUAL(result.m_journeys.size(), 1, ());
  TEST_EQUAL(world.TripIds(result.m_journeys[0]), Ids({"1", "2-13"}), ());
  TEST_EQUAL(result.m_journeys[0].m_walks[1].m_sec, kCrowSecBC, ());

  world.m_walk.m_routes[{kPosB, kPosC}] = 200;
  result = world.Plan();
  TEST_EQUAL(result.m_journeys.size(), 1, ());
  TEST_EQUAL(world.TripIds(result.m_journeys[0]), Ids({"1", "2-15"}), ());
  TEST_EQUAL(result.m_journeys[0].m_walks[1].m_sec, 200, ());
  TEST_EQUAL(result.m_journeys[0].m_arrivalUtc, JourneyUtc(kTuesday, Sec(8, 28)), ());

  // Longer, but there is time.
  world.m_walk.m_routes[{kPosB, kPosC}] = 120;
  TEST_EQUAL(world.TripIds(world.Plan().m_journeys.at(0)), Ids({"1", "2-13"}), ());
}

UNIT_TEST(JourneyPlanner_ThreeRepeatsAtMost)
{
  // Each stop near B is the best way on until its walk is known.
  uint32_t constexpr kStopCount = 5;
  auto b = FarStops();
  std::vector<ms::LatLon> stops;
  AddRide(b, "1", 0, kStopA, kStopB, Sec(8, 0), Sec(8, 10));
  for (uint32_t i = 0; i < kStopCount; ++i)
  {
    stops.emplace_back(kPosC.m_lat, kPosC.m_lon + 0.00001 * (i + 1));
    auto const stop = b.AddStop({"near" + std::to_string(i), "", stops.back()});
    AddRide(b, "near" + std::to_string(i), 1, stop, kStopD, Sec(8, 14), Sec(8, 30 + i));
  }
  AddRide(b, "slow", 0, kStopA, kStopD, Sec(8, 1), Sec(9, 0));
  World world(b.Build());

  for (uint32_t wrong = 0; wrong < kStopCount; ++wrong)
  {
    auto const result = world.Plan();
    std::vector<Ids> found;
    for (Journey const & journey : result.m_journeys)
      found.push_back(world.TripIds(journey));
    std::vector<Ids> expected{{"slow"}};
    if (wrong <= 3)
      expected.insert(expected.begin(), {"1", "near" + std::to_string(wrong)});
    TEST_EQUAL(found, expected, (wrong));
    world.m_walk.m_routes[{kPosB, stops[wrong]}] = 500;
  }
}

// The transfer of the first journey is shorter than its estimate, so the second one, which arrives later to walk less,
// has nothing left for it.
UNIT_TEST(JourneyPlanner_ReplacesWhatTurnsOutWorse)
{
  auto b = FarStops();
  auto const stopE = b.AddStop({"E", "E", {43.6, 1.6}});
  auto const stopF = b.AddStop({"F", "F", {43.6, 1.6004}});
  AddRide(b, "1", 0, kStopA, kStopB, Sec(8, 0), Sec(8, 10));
  AddRide(b, "1-on", 1, kStopC, kStopD, Sec(8, 13), Sec(8, 23));
  AddRide(b, "2", 0, kStopA, stopE, Sec(8, 0), Sec(8, 10));
  AddRide(b, "2-on", 0, stopF, kStopD, Sec(8, 13), Sec(8, 24));
  AddRide(b, "3", 0, kStopA, kStopD, Sec(8, 20), Sec(9, 40));
  AddRide(b, "4", 1, kStopA, kStopD, Sec(8, 40), Sec(10, 0));
  World world(b.Build());
  world.m_walk.m_routes[{kPosB, kPosC}] = 76;
  TEST_EQUAL(world.FirstTripIds(world.Plan()), Ids({"1", "2", "3"}), ());
  world.m_walk.m_routes[{kPosB, kPosC}] = 20;
  TEST_EQUAL(world.FirstTripIds(world.Plan()), Ids({"1", "3", "4"}), ());
}

// With the estimated walk the journey with a transfer beats the direct one, which leaves before it and arrives after
// it. With the real one it does not.
UNIT_TEST(JourneyPlanner_LongerTransferNoLongerBeats)
{
  for (bool const isPublished : {false, true})
  {
    auto b = FarStops();
    AddRide(b, "1", 0, kStopA, kStopB, Sec(8, 0), Sec(8, 10));
    AddRide(b, "1-on", 1, kStopC, kStopD, Sec(8, 20), Sec(8, 30));
    AddRide(b, "direct", 0, kStopA, kStopD, Sec(7, 56), Sec(8, 35));
    if (isPublished)
      b.AddTransfer(kStopB, kStopC, 590);
    World world(b.Build());
    for (bool const isArriveBy : {false, true})
    {
      world.m_kind = isArriveBy ? Kind::ArriveBy : Kind::DepartAt;
      world.m_utc = JourneyUtc(kTuesday, isArriveBy ? Sec(8, 45) : Sec(7, 0));
      world.m_walk.m_routes[{kPosB, kPosC}] = 76;
      TEST_EQUAL(world.FirstTripIds(world.Plan()), Ids({"1"}), (isPublished, isArriveBy));
      world.m_walk.m_routes[{kPosB, kPosC}] = 540;
      TEST_EQUAL(world.FirstTripIds(world.Plan()), Ids({"direct", "1"}), (isPublished, isArriveBy));
    }
  }
}

UNIT_TEST(JourneyPlanner_TransferOverTenMinutes)
{
  World world(TwoLines({Sec(8, 13), Sec(8, 40)}));
  world.m_walk.m_routes[{kPosB, kPosC}] = 600;
  TEST_EQUAL(world.TripIds(world.Plan().m_journeys.at(0)), Ids({"1", "2-40"}), ());
  world.m_walk.m_routes[{kPosB, kPosC}] = 601;
  TEST_EQUAL(world.Plan().m_status, Status::NoJourney, ());

  auto b = FarStops();
  AddRide(b, "1", 0, kStopA, kStopB, Sec(8, 0), Sec(8, 10));
  AddRide(b, "2", 1, kStopC, kStopD, Sec(8, 25), Sec(8, 35));
  b.AddTransfer(kStopB, kStopC, 900);
  World published(b.Build());
  published.m_walk.m_routes[{kPosB, kPosC}] = 601;
  TEST_EQUAL(published.Plan().m_journeys.at(0).m_walks[1].m_sec, 601, ());

  // There is time for the walk, and the three best journeys, each with other lines, need it.
  b = FarStops();
  for (uint32_t const minute : {0, 10, 20})
  {
    AddRide(b, "1-" + std::to_string(minute), minute == 10, kStopA, kStopB, Sec(8, minute), Sec(8, minute + 10));
    AddRide(b, "2-" + std::to_string(minute), minute == 0, kStopC, kStopD, Sec(8, minute + 22), Sec(8, minute + 32));
  }
  AddRide(b, "slow", 0, kStopA, kStopD, Sec(8, 30), Sec(10, 0));
  world.m_timetables[0] = b.Build();
  TEST_EQUAL(world.FirstTripIds(world.Plan()), Ids({"slow"}), ());
}

UNIT_TEST(JourneyPlanner_NoRouteKeepsTheEstimate)
{
  World world(TwoLines({Sec(8, 13)}));
  auto & routes = world.m_walk.m_routes;
  routes[{world.m_start, kPosA}] = routes[{kPosB, kPosC}] = routes[{kPosD, world.m_destination}] = std::nullopt;
  auto const result = world.Plan();
  TEST_EQUAL(result.m_journeys.size(), 1, ());
  auto const & walks = result.m_journeys[0].m_walks;
  TEST_EQUAL(walks[0].m_sec, 120, ());
  TEST_EQUAL(walks[1].m_sec, 76, ());
  TEST_EQUAL(walks[2].m_sec, 180, ());
  TEST_EQUAL(walks[1].m_path, std::vector({kPosB, kPosC}), ());
  TEST_ALMOST_EQUAL_ABS(walks[1].m_distanceM, 80.6, 0.1, ());
  for (auto const & walk : walks)
    TEST(walk.m_estimated && walk.m_path.size() == 2, ());
}

// The estimates say that all is near, but there is a river in between.
UNIT_TEST(JourneyPlanner_NoWay)
{
  auto constexpr kNoWay = FakeWalkRouter::kNoWay;
  auto b = FarStops();
  AddRide(b, "1", 0, kStopA, kStopB, Sec(8, 0), Sec(8, 10));
  AddRide(b, "2", 1, kStopC, kStopD, Sec(8, 40), Sec(8, 50));
  AddRide(b, "slow", 0, kStopA, kStopD, Sec(8, 30), Sec(10, 0));
  World world(b.Build());
  TEST_EQUAL(world.FirstTripIds(world.Plan()), Ids({"1", "slow"}), ());
  world.m_walk.m_routes[{kPosB, kPosC}] = kNoWay;
  TEST_EQUAL(world.FirstTripIds(world.Plan()), Ids({"slow"}), ());
  TEST(std::ranges::all_of(world.m_walk.m_routeLimits, [](uint32_t sec) { return sec == 2400; }), ());

  // Nothing else to ride, and no other stop.
  world.m_timetables[0] = TwoLines({Sec(8, 13)});
  TEST_EQUAL(world.Plan().m_status, Status::NoJourney, ());
  for (bool const isStart : {true, false})
  {
    World direct(Direct({Sec(8, 0)}));
    auto const way = isStart ? std::pair(direct.m_start, kPosA) : std::pair(kPosD, direct.m_destination);
    direct.m_walk.m_routes[way] = kNoWay;
    auto const result = direct.Plan();
    TEST_EQUAL(result.m_status, Status::NoTimetable, (isStart));
    TEST(result.m_journeys.empty(), (isStart));
    TEST_EQUAL(std::ranges::count(direct.m_walk.m_routeCalls, way), 1, ("The stop is not tried again", isStart));
    TEST(!base::IsExist(direct.m_walk.m_walkTimesCalls, 2400), ("Nor looked for again", isStart));
  }

  // What it hides comes back: a transfer elsewhere, or another stop.
  b = FarStops();
  ms::LatLon constexpr posE(43.6, 1.7);
  auto const stopE = b.AddStop({"E", "", posE});
  auto const stopF = b.AddStop({"F", "", Away(posE, 400)});
  AddRide(b, "1", 0, kStopA, kStopB, Sec(8, 0), Sec(8, 10));
  AddRide(b, "2", 1, kStopC, kStopD, Sec(8, 40), Sec(8, 50));
  AddRide(b, "before", 0, kStopA, stopE, Sec(7, 59), Sec(8, 10));
  AddRide(b, "before-on", 1, stopF, kStopD, Sec(8, 40), Sec(8, 51));
  world.m_timetables[0] = b.Build();
  world.m_walk.m_routes.erase({kPosB, kPosC});
  TEST_EQUAL(world.FirstTripIds(world.Plan()), Ids({"1"}), ());
  world.m_walk.m_routes[{kPosB, kPosC}] = kNoWay;
  TEST_EQUAL(world.FirstTripIds(world.Plan()), Ids({"before"}), ());

  b = FarStops();
  auto const stopNear = b.AddStop({"near", "", Away(kPosA, 60)});
  AddRide(b, "1", 0, kStopA, kStopD, Sec(8, 0), Sec(8, 10));
  AddRide(b, "before", 0, stopNear, kStopD, Sec(7, 59), Sec(8, 10));
  World twoStops(b.Build());
  TEST_EQUAL(twoStops.FirstTripIds(twoStops.Plan()), Ids({"1"}), ());
  twoStops.m_walk.m_routes[{twoStops.m_start, kPosA}] = kNoWay;
  TEST_EQUAL(twoStops.FirstTripIds(twoStops.Plan()), Ids({"before"}), ());

  // The operator knows a corridor.
  b = FarStops();
  AddRide(b, "1", 0, kStopA, kStopB, Sec(8, 0), Sec(8, 10));
  AddRide(b, "2", 1, kStopC, kStopD, Sec(8, 13), Sec(8, 23));
  b.AddTransfer(kStopB, kStopC, 180);
  world.m_timetables[0] = b.Build();
  auto const result = world.Plan();
  TEST_EQUAL(world.FirstTripIds(result), Ids({"1"}), ());
  TEST_EQUAL(result.m_journeys[0].m_walks[1].m_sec, 180, ());
  TEST(result.m_journeys[0].m_walks[1].m_estimated, ());
}

UNIT_TEST(JourneyPlanner_PublishedTransferTimeWins)
{
  auto b = FarStops();
  AddRide(b, "1", 0, kStopA, kStopB, Sec(8, 0), Sec(8, 10));
  AddRide(b, "2", 1, kStopC, kStopD, Sec(8, 13), Sec(8, 23));
  b.AddTransfer(kStopB, kStopC, 180);
  World world(b.Build());

  TEST_EQUAL(world.Plan().m_journeys.at(0).m_walks[1].m_sec, kCrowSecBC, ());
  world.m_walk.m_routes[{kPosB, kPosC}] = 1000;
  auto result = world.Plan();
  TEST_EQUAL(result.m_journeys.size(), 1, ());
  TEST_EQUAL(result.m_journeys[0].m_walks[1].m_sec, 180, ());
  TEST(!result.m_journeys[0].m_walks[1].m_estimated, ());
  world.m_walk.m_routes[{kPosB, kPosC}] = std::nullopt;
  result = world.Plan();
  TEST_EQUAL(result.m_journeys.size(), 1, ());
  TEST_EQUAL(result.m_journeys[0].m_walks[1].m_sec, 76, ());
  TEST(result.m_journeys[0].m_walks[1].m_estimated, ());
}

UNIT_TEST(JourneyPlanner_ChangeAtTheSameStop)
{
  for (auto const publishedSec :
       {std::optional<uint32_t>(), std::optional<uint32_t>(120), std::optional(kForbiddenTransfer)})
  {
    auto b = FarStops();
    AddRide(b, "1", 0, kStopA, kStopB, Sec(8, 0), Sec(8, 10));
    AddRide(b, "2", 1, kStopB, kStopD, Sec(8, 12), Sec(8, 22));
    AddRide(b, "slow", 0, kStopA, kStopD, Sec(8, 1), Sec(9, 0));
    if (publishedSec)
      b.AddTransfer(kStopB, kStopB, *publishedSec);
    World world(b.Build());
    auto const result = world.Plan();
    if (publishedSec == kForbiddenTransfer)
    {
      TEST_EQUAL(world.FirstTripIds(result), Ids({"slow"}), ());
      continue;
    }
    TEST_EQUAL(result.m_journeys.size(), 2, ());
    TEST_EQUAL(world.TripIds(result.m_journeys[0]), Ids({"1", "2"}), ());
    JourneyWalk const & change = result.m_journeys[0].m_walks[1];
    TEST_EQUAL(change.m_sec, 0, ());
    TEST(!change.m_estimated && change.m_path.empty(), ());
    TEST_EQUAL(world.m_walk.m_routeCalls.size(), 2, ("Only the ends"));
  }
}

// Another stop, A2, is a little further from the start than A.
struct TwoAccessStops
{
  ms::LatLon m_pos2 = Away(kPosA, 180);
  World m_world{Make(m_pos2)};

  static Timetable Make(ms::LatLon const & pos2)
  {
    auto b = FarStops();
    auto const stop2 = b.AddStop({"A2", "A2", pos2});
    AddRide(b, "a", 0, kStopA, kStopD, Sec(8, 0), Sec(8, 20));
    AddRide(b, "a2", 1, stop2, kStopD, Sec(8, 0), Sec(8, 21));
    return b.Build();
  }
};

UNIT_TEST(JourneyPlanner_AccessLongerThanSaid)
{
  TwoAccessStops stops;
  World & world = stops.m_world;
  TEST_EQUAL(world.FirstTripIds(world.Plan()), Ids({"a"}), ());

  // Still possible, but now worse than the other stop.
  world.m_walk.m_routes[{world.m_start, kPosA}] = 1100;
  auto result = world.Plan();
  TEST_EQUAL(world.FirstTripIds(result), Ids({"a", "a2"}), ());
  TEST_EQUAL(result.m_journeys[0].m_departureUtc, JourneyUtc(kTuesday, Sec(8, 0) - 60 - 1100), ());

  // Too late for A today.
  world.m_utc = JourneyUtc(kTuesday, Sec(7, 45));
  result = world.Plan();
  TEST_EQUAL(world.FirstTripIds(result), Ids({"a2", "a"}), ());
  TEST_GREATER(result.m_journeys[1].m_departureUtc, JourneyUtc(kTuesday, Sec(24, 0)), ());

  // Beyond 20 minutes, A is not a stop to walk to when there is another one.
  world.m_utc = JourneyUtc(kTuesday, Sec(7, 0));
  world.m_walk.m_routes[{world.m_start, kPosA}] = 1978;
  TEST_EQUAL(world.FirstTripIds(world.Plan()), Ids({"a2"}), ());
  world.m_walk.m_routes[{world.m_start, kPosA}] = FakeWalkRouter::kNoWay;
  TEST_EQUAL(world.FirstTripIds(world.Plan()), Ids({"a2"}), ());
}

// As many stops as searches, all too far to catch the trip at 08:00.
UNIT_TEST(JourneyPlanner_NoImpossibleDeparture)
{
  auto b = FarStops();
  World world(FarStops().Build());
  world.m_utc = JourneyUtc(kTuesday, Sec(7, 45));
  for (uint32_t i = 0; i < 4; ++i)
  {
    ms::LatLon const pos = Away(kPosA, 10 * i);
    auto const stop = b.AddStop({"near" + std::to_string(i), "", pos});
    AddRide(b, "", 0, stop, kStopD, Sec(8, 0), Sec(8, 20 + i));
    world.m_walk.m_routes[{world.m_start, pos}] = 1190;
  }
  world.m_timetables[0] = b.Build();
  for (Journey const & journey : world.Plan().m_journeys)
    TEST_GREATER(journey.m_departureUtc, JourneyUtc(kTuesday, Sec(24, 0)), ());
}

UNIT_TEST(JourneyPlanner_OnlyAccessLongerThanSaid)
{
  World world(Direct({Sec(8, 0)}));
  world.m_walk.m_routes[{world.m_start, kPosA}] = 1978;
  auto const result = world.Plan();
  TEST_EQUAL(result.m_journeys.size(), 1, ());
  TEST_EQUAL(result.m_journeys[0].m_walks[0].m_sec, 1978, ());
  TEST_EQUAL(world.m_walk.m_walkTimesCalls, std::vector<uint32_t>({1200, 1200, 2400}), ());

  world.m_walk.m_routes[{world.m_start, kPosA}] = 2401;
  TEST_EQUAL(world.Plan().m_status, Status::NoTimetable, ());
}

UNIT_TEST(JourneyPlanner_EgressLongerThanSaid)
{
  World world(Direct({Sec(8, 0), Sec(8, 10)}));
  world.m_walk.m_routes[{kPosD, world.m_destination}] = 500;
  auto result = world.Plan();
  TEST_EQUAL(result.m_journeys.size(), 2, ());
  TEST_EQUAL(result.m_journeys[0].m_arrivalUtc, JourneyUtc(kTuesday, Sec(8, 20) + 500), ());

  world.m_kind = Kind::ArriveBy;
  world.m_utc = JourneyUtc(kTuesday, Sec(8, 34));
  result = world.Plan();
  TEST_EQUAL(world.FirstTripIds(result), Ids({"480"}), ("The one at 08:10 arrives at 08:38:20"));
}

UNIT_TEST(JourneyPlanner_ShorterEndsAreUsed)
{
  World world(Direct({Sec(8, 0)}));
  size_t offsetCount = 0;
  world.m_offset = [&](std::string const &, int64_t)
  {
    ++offsetCount;
    return 3600;
  };
  world.Plan();
  size_t const withoutRepeat = std::exchange(offsetCount, 0);

  world.m_walk.m_routes[{world.m_start, kPosA}] = 70;
  world.m_walk.m_routes[{kPosD, world.m_destination}] = 100;
  auto const result = world.Plan();
  TEST_EQUAL(result.m_journeys.size(), 1, ());
  TEST_EQUAL(result.m_journeys[0].m_departureUtc, JourneyUtc(kTuesday, Sec(7, 57, 50)), ());
  TEST_EQUAL(result.m_journeys[0].m_arrivalUtc, JourneyUtc(kTuesday, Sec(8, 21, 40)), ());
  TEST_EQUAL(offsetCount, withoutRepeat, ("Nothing to search again"));
}

UNIT_TEST(JourneyPlanner_WindowGrowsUntilThree)
{
  World world(Direct({Sec(7, 30), Sec(8, 0), Sec(12, 0)}));
  TEST_EQUAL(world.FirstTripIds(world.Plan()), Ids({"450", "480", "720"}), ());

  world.m_timetables[0] = Direct({Sec(27, 0)});
  TEST_EQUAL(world.FirstTripIds(world.Plan()), Ids({"1620"}), ("After 20 hours"));

  // The first service day is Monday. One leaves 24 hours after the request but for a second, the other 24 hours after.
  world.m_utc = JourneyUtc(kMonday, Sec(7, 0));
  world.m_timetables[0] = Direct({Sec(31, 2, 59)});
  TEST_EQUAL(world.Plan().m_status, Status::Ok, ());
  world.m_timetables[0] = Direct({Sec(31, 3)});
  TEST_EQUAL(world.Plan().m_status, Status::NoJourney, ());
}

// Three journeys of line 1 within two hours, and one of line 2 later, which would be preferred if it was looked for.
UNIT_TEST(JourneyPlanner_WindowStopsAtThree)
{
  auto b = FarStops();
  for (uint32_t const minute : {10, 20, 30})
    AddRide(b, "1-" + std::to_string(minute), 0, kStopA, kStopD, Sec(8, minute), Sec(8, minute + 20));
  AddRide(b, "2", 1, kStopA, kStopD, Sec(12, 0), Sec(12, 20));
  World world(b.Build());
  TEST_EQUAL(world.FirstTripIds(world.Plan()), Ids({"1-10", "1-20", "1-30"}), ());
  world.m_utc = JourneyUtc(kTuesday, Sec(8, 10));
  TEST_EQUAL(world.FirstTripIds(world.Plan()), Ids({"1-20", "1-30", "2"}), ());
}

// Three trips within two hours are enough only when nothing that leaves later gets there before them.
UNIT_TEST(JourneyPlanner_ExpressAfterTheWindow)
{
  auto const make = [](std::vector<uint32_t> const & laterHours)
  {
    auto b = FarStops();
    for (uint32_t const minute : {10, 20, 30})
      AddRide(b, "slow" + std::to_string(minute), 0, kStopA, kStopD, Sec(8, minute), Sec(12, minute));
    AddRide(b, "express", 1, kStopA, kStopD, Sec(10, 30), Sec(10, 50));
    for (uint32_t const hour : laterHours)
      AddRide(b, std::to_string(hour), 0, kStopA, kStopD, Sec(hour, 0), Sec(hour, 20));
    return b.Build();
  };
  World world(make({}));
  world.m_utc = JourneyUtc(kTuesday, Sec(8, 0));
  TEST_EQUAL(world.FirstTripIds(world.Plan()), Ids({"express"}), ());
  // The rest of the day makes up for those that it replaces.
  world.m_timetables[0] = make({15, 20});
  TEST_EQUAL(world.FirstTripIds(world.Plan()), Ids({"express", "15", "20"}), ());
}

// The first express takes the place of the three slow journeys, but has a change. The two direct trips offered with it
// are slower still, and only the second express is better than those.
UNIT_TEST(JourneyPlanner_ExpressAfterAnother)
{
  auto b = FarStops();
  auto addWithChange = [&b, count = 0](std::string const & id, uint32_t departureSec, uint32_t arrivalSec) mutable
  {
    auto const stop = b.AddStop({"far" + std::to_string(count), "", {43.6, 1.6 + 0.1 * count}});
    ++count;
    AddRide(b, id, 0, kStopA, stop, departureSec, arrivalSec - 600);
    AddRide(b, id + "-on", 1, stop, kStopD, arrivalSec - 300, arrivalSec);
  };
  for (uint32_t const minute : {10, 20, 30})
    addWithChange("slow" + std::to_string(minute), Sec(8, minute), Sec(11, minute));
  for (uint32_t const minute : {40, 50})
    AddRide(b, "slower" + std::to_string(minute), 0, kStopA, kStopD, Sec(8, minute), Sec(12, minute));
  addWithChange("express1", Sec(10, 15), Sec(11, 5));
  AddRide(b, "express2", 0, kStopA, kStopD, Sec(11, 30), Sec(12, 0));
  AddRide(b, "15:00", 0, kStopA, kStopD, Sec(15, 0), Sec(15, 20));
  World world(b.Build());
  world.m_utc = JourneyUtc(kTuesday, Sec(8, 0));
  TEST_EQUAL(world.FirstTripIds(world.Plan()), Ids({"express1", "express2", "15:00"}), ());
}

// The first express leaves 24 hours after the request but for a second, the other 24 hours after.
UNIT_TEST(JourneyPlanner_ExpressTheNextDay)
{
  for (bool const isWithinADay : {true, false})
  {
    auto b = FarStops();
    for (uint32_t const minute : {10, 20, 30})
      AddRide(b, "slow" + std::to_string(minute), 0, kStopA, kStopD, Sec(7, minute), Sec(33, minute));
    AddRide(b, "express", 0, kStopA, kStopD, Sec(31, isWithinADay ? 2 : 3, isWithinADay ? 59 : 0), Sec(31, 30));
    World world(b.Build());
    world.m_utc = JourneyUtc(kMonday, Sec(7, 0));
    auto const expected = isWithinADay ? Ids({"express"}) : Ids({"slow10", "slow20", "slow30"});
    TEST_EQUAL(world.FirstTripIds(world.Plan()), expected, (isWithinADay));
  }
}

// The three best journeys walk more than the whole way on foot. What is offered instead must be the best too.
UNIT_TEST(JourneyPlanner_ExpressWhenWalkingIsBetter)
{
  auto b = FarStops();
  ms::LatLon const destination = Away(kPosA, 25 * 60);
  auto const stopE = b.AddStop({"E", "E", destination});
  auto const beyond = b.AddStop({"beyond", "", Away(destination, 13 * 60)});
  for (uint32_t i = 0; i < 3; ++i)
  {
    auto const before = b.AddStop({"before" + std::to_string(i), "", Away(kPosA, -13 * 60 - 5 * i)});
    AddRide(b, "", 0, before, beyond, Sec(7, 30 + i), Sec(7, 40 + i));
  }
  AddRide(b, "slow", 0, kStopA, stopE, Sec(8, 30), Sec(14, 0));
  AddRide(b, "express", 0, kStopA, stopE, Sec(10, 30), Sec(10, 40));
  World world(b.Build());
  world.m_start = kPosA;
  world.m_destination = destination;
  auto const result = world.Plan();
  TEST(result.m_walkOnly, ());
  TEST_EQUAL(world.FirstTripIds(result), Ids({"express"}), ());
}

// Three journeys that walk as much as the whole way on foot are found first. They are no reason not to look further.
UNIT_TEST(JourneyPlanner_WindowDoesNotStopAtWalks)
{
  auto const make = [](ms::LatLon const & destination)
  {
    auto b = FarStops();
    auto const stopE = b.AddStop({"E", "E", destination});
    auto const beyond = b.AddStop({"beyond", "", Away(destination, 13 * 60)});
    for (uint32_t i = 0; i < 3; ++i)
    {
      auto const before = b.AddStop({"before" + std::to_string(i), "", Away(kPosA, -13 * 60 - 5 * i)});
      AddRide(b, "", 0, before, beyond, Sec(7, 30 + i), Sec(7, 40 + i));
    }
    AddRide(b, "noon", 0, kStopA, stopE, Sec(12, 0), Sec(12, 10));
    return b.Build();
  };
  ms::LatLon const destination = Away(kPosA, 25 * 60);
  World world(make(destination));
  world.m_start = kPosA;
  world.m_destination = destination;
  auto const result = world.Plan();
  TEST(result.m_walkOnly, ());
  TEST_EQUAL(world.FirstTripIds(result), Ids({"noon"}), ());
}

UNIT_TEST(JourneyPlanner_ArriveBy)
{
  World world(Direct({Sec(3, 0), Sec(7, 0), Sec(7, 30), Sec(8, 0), Sec(8, 10)}));
  world.m_kind = Kind::ArriveBy;
  world.m_utc = JourneyUtc(kTuesday, Sec(8, 23));
  TEST_EQUAL(world.FirstTripIds(world.Plan()), Ids({"420", "450", "480"}), ());
  world.m_utc = JourneyUtc(kTuesday, Sec(8, 22, 59));
  TEST_EQUAL(world.FirstTripIds(world.Plan()), Ids({"180", "420", "450"}), ());

  // Leaves at 07:57 the day before.
  world.m_timetables[0] = Direct({Sec(8, 0)});
  world.m_utc = JourneyUtc(kTuesday, Sec(7, 57));
  TEST_EQUAL(world.Plan().m_status, Status::Ok, ());
  world.m_utc = JourneyUtc(kTuesday, Sec(7, 57, 1));
  TEST_EQUAL(world.Plan().m_status, Status::NoJourney, ());
}

// Three evening trips that wait for a morning one, each with other lines, and direct trips of 20 minutes.
Timetable Night(std::vector<uint32_t> const & morningDepartures, bool withSlow = false)
{
  auto b = FarStops();
  if (withSlow)
    AddRide(b, "slow", 0, kStopA, kStopD, Sec(23, 35), Sec(29, 50));
  for (uint32_t i = 0; i < 3; ++i)
  {
    auto const stop = b.AddStop({"far" + std::to_string(i), "", {43.6, 1.6 + 0.1 * i}});
    AddRide(b, "evening" + std::to_string(i), i == 1, kStopA, stop, Sec(23, 40 + 10 * i), Sec(24, 10 * i));
    AddRide(b, "early" + std::to_string(i), i == 2, stop, kStopD, Sec(5, 30 + 10 * i), Sec(6, 10 * i));
  }
  for (uint32_t const sec : morningDepartures)
    AddRide(b, std::to_string(sec / 60), 0, kStopA, kStopD, sec, sec + 1200);
  return b.Build();
}

UNIT_TEST(JourneyPlanner_NightWaitsDoNotHideTheMorning)
{
  World world(Night({}));
  world.m_utc = JourneyUtc(kTuesday, Sec(23, 30));
  TEST_EQUAL(world.FirstTripIds(world.Plan()), Ids({"evening0", "evening1", "evening2"}), ());
  world.m_timetables[0] = Night({Sec(7, 0), Sec(7, 10), Sec(7, 20)});
  TEST_EQUAL(world.FirstTripIds(world.Plan()), Ids({"evening0", "evening1", "420"}), ());
  world.m_timetables[0] = Night({Sec(7, 0)});
  TEST_EQUAL(world.FirstTripIds(world.Plan()), Ids({"evening0", "evening1", "420"}), ());
  // Only some of them are there before the trips of the morning.
  world.m_timetables[0] = Night({Sec(5, 55), Sec(7, 0), Sec(7, 10)});
  TEST_EQUAL(world.FirstTripIds(world.Plan()), Ids({"evening0", "evening1", "355"}), ());
  world.m_timetables[0] = Night({Sec(5, 45), Sec(7, 0), Sec(7, 10)});
  TEST_EQUAL(world.FirstTripIds(world.Plan()), Ids({"evening0", "345", "420"}), ());
  world.m_timetables[0] = Night({Sec(5, 45), Sec(7, 0)});
  TEST_EQUAL(world.FirstTripIds(world.Plan()), Ids({"evening0", "345", "420"}), ());
  world.m_timetables[0] = Night({Sec(5, 45)});
  TEST_EQUAL(world.FirstTripIds(world.Plan()), Ids({"evening0", "345"}), ());
  // The slow trip of the evening gets there before all of them.
  world.m_timetables[0] = Night({}, true /* withSlow */);
  TEST_EQUAL(world.FirstTripIds(world.Plan()), Ids({"slow", "evening0", "evening1"}), ());
  world.m_timetables[0] = Night({Sec(7, 0), Sec(7, 10)}, true /* withSlow */);
  TEST_EQUAL(world.FirstTripIds(world.Plan()), Ids({"slow", "420", "430"}), ());
  // There before those of the evening.
  world.m_timetables[0] = Night({Sec(5, 0)});
  TEST_EQUAL(world.FirstTripIds(world.Plan()), Ids({"300"}), ());
}

// One waits all night on the lines of the only journey that does not, and two others on their own.
UNIT_TEST(JourneyPlanner_PlacesLeftToOtherLines)
{
  auto b = FarStops();
  AddRide(b, "evening", 0, kStopA, kStopB, Sec(23, 35), Sec(23, 45));
  AddRide(b, "evening-on", 0, kStopB, kStopD, Sec(23, 50), Sec(23, 59));
  // They leave and arrive one after the other.
  std::pair<RouteIdx, RouteIdx> constexpr kLines[] = {{0, 0}, {0, 1}, {1, 1}};
  for (uint32_t i = 0; i < 3; ++i)
  {
    auto const id = "night" + std::to_string(i);
    auto const far = b.AddStop({"far" + id, "", {43.6, 1.6 + 0.1 * i}});
    auto const nearer = b.AddStop({"near" + id, "", Away(kPosD, 60 * (i + 1))});
    AddRide(b, id, kLines[i].first, kStopA, far, Sec(23, 40 + i), Sec(23, 50));
    AddRide(b, id + "-on", kLines[i].second, far, nearer, Sec(6, 10 * i), Sec(6, 10 * i + 5));
  }
  World world(b.Build());
  world.m_start = kPosA;
  world.m_destination = Away(kPosD, 180);
  world.m_utc = JourneyUtc(kTuesday, Sec(23, 30));
  TEST_EQUAL(world.FirstTripIds(world.Plan()), Ids({"evening", "night1", "night2"}), ());
}

// The first departure of the morning takes the lines of the trip that waits all night. Two other ways have lines of
// their own, but are much slower.
UNIT_TEST(JourneyPlanner_MorningOnTheLinesOfTheNight)
{
  auto b = FarStops();
  AddRide(b, "evening", 0, kStopA, kStopB, Sec(23, 40), Sec(23, 50));
  AddRide(b, "early", 0, kStopB, kStopD, Sec(5, 30), Sec(6, 0));
  AddRide(b, "morning", 0, kStopA, kStopB, Sec(5, 25), Sec(5, 35));
  AddRide(b, "on", 0, kStopB, kStopD, Sec(6, 30), Sec(6, 50));
  AddRide(b, "slow", 1, kStopA, kStopD, Sec(5, 40), Sec(9, 0));
  AddRide(b, "slower", 1, kStopA, kStopB, Sec(5, 50), Sec(6, 40));
  AddRide(b, "slower-on", 1, kStopB, kStopD, Sec(7, 0), Sec(9, 10));
  World world(b.Build());
  world.m_utc = JourneyUtc(kTuesday, Sec(23, 30));
  TEST_EQUAL(world.FirstTripIds(world.Plan()), Ids({"evening", "morning", "slow"}), ());
}

// A change at B of two hours, on top of the time that the change takes, then of a second more.
UNIT_TEST(JourneyPlanner_LongestWait)
{
  for (uint32_t const publishedSec : {60, 180})
  {
    for (uint32_t const more : {0, 1})
    {
      auto b = FarStops();
      b.AddTransfer(kStopB, kStopB, publishedSec);
      AddRide(b, "wait", 0, kStopA, kStopB, Sec(7, 10), Sec(7, 20));
      AddRide(b, "2", 1, kStopB, kStopD, Sec(9, 20) + publishedSec + more, Sec(9, 40));
      AddRide(b, "8:00", 0, kStopA, kStopD, Sec(8, 0), Sec(9, 50));
      AddRide(b, "8:10", 0, kStopA, kStopD, Sec(8, 10), Sec(10, 0));
      AddRide(b, "9:30", 1, kStopA, kStopD, Sec(9, 30), Sec(10, 15));
      World world(b.Build());
      // The other line at 09:30 is preferred once it is looked for.
      auto const expected = more == 0 ? Ids({"wait", "8:00", "8:10"}) : Ids({"wait", "8:00", "9:30"});
      TEST_EQUAL(world.FirstTripIds(world.Plan()), expected, (publishedSec, more));
    }
  }
}

UNIT_TEST(JourneyPlanner_ExpiredNetwork)
{
  auto const make = [](std::vector<uint8_t> const & days, std::string const & id)
  {
    TimetableBuilder b;
    b.SetAgency("Test", "Etc/GMT-1");
    b.AddRoute({"1", "1", "Line 1"});
    auto const service = b.AddService("");
    for (uint8_t const day : days)
      b.AddServiceDate(service, Date{2026, 12, day});
    b.AddStop({"A", "A", kPosA});
    b.AddStop({"D", "D", kPosD});
    AddRide(b, id, 0, 0, 1, Sec(8, 0), Sec(8, 20));
    return b.Build();
  };

  // Ends on Monday.
  World world(make({13, 14}, "old"));
  world.m_timetables.push_back(make({14, 15, 16}, "new"));
  auto result = world.Plan();
  TEST_EQUAL(world.FirstTripIds(result), Ids({"new"}), ());
  TEST_EQUAL(result.m_journeys[0].m_rides[0].m_network, 1, ());
  TEST_EQUAL(result.m_expired.size(), 1, ());
  TEST_EQUAL(result.m_expired[0].m_networkId, "id0", ());
  TEST_EQUAL(result.m_expired[0].m_networkName, "name0", ());
  TEST_EQUAL(result.m_expired[0].m_validTo, kMonday, ());

  world.m_timetables.pop_back();
  result = world.Plan();
  TEST_EQUAL(result.m_status, Status::NoTimetable, ());
  TEST_EQUAL(result.m_expired.size(), 1, ());

  // The day of the request counts, not today.
  world.m_utc = JourneyUtc(kMonday, Sec(7, 0));
  result = world.Plan();
  TEST_EQUAL(world.FirstTripIds(result), Ids({"old"}), ());
  TEST(result.m_expired.empty(), ());

  // A stop of the network that has ended does not hide one at 25 minutes, nor call for a map when there is no other.
  world.m_utc = JourneyUtc(kTuesday, Sec(7, 0));
  ms::LatLon const further = Away(kPosA, 25 * 60);
  auto b = EmptyJourneyNetwork();
  b.AddStop({"further", "", further});
  b.AddStop({"D", "D", kPosD});
  AddRide(b, "further", 0, 0, 1, Sec(8, 0), Sec(8, 20));
  world.m_timetables.push_back(b.Build());
  world.m_start = kPosA;
  TEST_EQUAL(world.FirstTripIds(world.Plan()), Ids({"further"}), ());
  world.m_start = kPosD;
  world.m_destination = Away(kPosA, -20 * 60);
  TEST_EQUAL(world.Plan().m_status, Status::NoTimetable, ());
  TEST(world.m_walk.m_walkTimesCalls.empty(), ());
  world.m_timetables.pop_back();

  // Far from both ends.
  world.m_utc = JourneyUtc(kTuesday, Sec(7, 0));
  world.m_start = Away(kPosA, -45 * 60);
  world.m_destination = Away(kPosD, 45 * 60);
  TEST(world.Plan().m_expired.empty(), ());
}

// Direct trips of 20 minutes every day from 13 December to |lastDay|.
Timetable Until(uint8_t lastDay, std::vector<uint32_t> const & departures)
{
  TimetableBuilder b;
  b.SetAgency("Test", "Etc/GMT-1");
  b.AddRoute({"1", "1", "Line 1"});
  auto const service = b.AddService("");
  for (uint8_t day = 13; day <= lastDay; ++day)
    b.AddServiceDate(service, Date{2026, 12, day});
  b.AddStop({"A", "A", kPosA});
  b.AddStop({"D", "D", kPosD});
  for (uint32_t const sec : departures)
    AddRide(b, std::to_string(sec / 60), 0, 0, 1, sec, sec + 1200);
  return b.Build();
}

// The network ends on Monday. Its last trip leaves at 00:35 on Tuesday.
UNIT_TEST(JourneyPlanner_MidnightAfterTheLastDay)
{
  World world(Until(14, {Sec(8, 0), Sec(22, 0), Sec(23, 0), Sec(24, 35)}));
  world.m_utc = JourneyUtc(kTuesday, Sec(0, 20));
  auto result = world.Plan();
  TEST_EQUAL(world.FirstTripIds(result), Ids({"1475"}), ());
  TEST_EQUAL(result.m_journeys[0].m_rides[0].m_serviceDate, kMonday, ());
  TEST_EQUAL(result.m_expired.size(), 1, ("It is over on the day of the request"));

  // Until the last trip has arrived.
  world.m_utc = JourneyUtc(kTuesday, Sec(0, 40));
  TEST_EQUAL(world.Plan().m_status, Status::NoJourney, ());
  world.m_utc = JourneyUtc(kTuesday, Sec(0, 56));
  TEST_EQUAL(world.Plan().m_status, Status::NoTimetable, ());

  world.m_kind = Kind::ArriveBy;
  world.m_utc = JourneyUtc(kTuesday, Sec(0, 20));
  result = world.Plan();
  TEST_EQUAL(world.FirstTripIds(result), Ids({"480", "1320", "1380"}), ());
  TEST_EQUAL(result.m_expired.size(), 1, ());
  world.m_utc = JourneyUtc(kTuesday, Sec(1, 0));
  TEST_EQUAL(world.FirstTripIds(world.Plan()), Ids({"1320", "1380", "1475"}), ());
  // The last trip arrived two hours before, then more.
  world.m_utc = JourneyUtc(kTuesday, Sec(2, 55));
  TEST_EQUAL(world.FirstTripIds(world.Plan()), Ids({"1320", "1380", "1475"}), ());
  for (uint32_t const sec : {Sec(2, 55, 1), Sec(18, 0)})
  {
    world.m_utc = JourneyUtc(kTuesday, sec);
    result = world.Plan();
    TEST_EQUAL(result.m_status, Status::NoTimetable, (sec));
    TEST_EQUAL(result.m_expired.size(), 1, (sec));
    TEST_EQUAL(result.m_expired[0].m_validTo, kMonday, (sec));
  }
}

// The day after the last one is not used, when the network has not ended yet.
UNIT_TEST(JourneyPlanner_NothingAfterTheLastDay)
{
  World world(Until(14, {Sec(8, 0), Sec(23, 0)}));
  world.m_utc = JourneyUtc(kMonday, Sec(12, 0));
  auto const result = world.Plan();
  TEST_EQUAL(world.FirstTripIds(result), Ids({"1380"}), ());
  TEST(result.m_expired.empty(), ());
}

// A stop of a network that has just ended is at the start, one of another network at 25 minutes. A faster trip of the
// first network leaves from 30 minutes away, which is too far with a stop nearby.
UNIT_TEST(JourneyPlanner_EndedNetworkDoesNotHideAnother)
{
  TimetableBuilder ended;
  ended.SetAgency("Test", "Etc/GMT-1");
  ended.AddRoute({"1", "1", "Line 1"});
  ended.AddServiceDate(ended.AddService(""), kMonday);
  ended.AddStop({"A", "A", kPosA});
  ended.AddStop({"D", "D", kPosD});
  ended.AddStop({"far", "", Away(kPosA, -30 * 60)});
  AddRide(ended, "1475", 0, 0, 1, Sec(24, 35), Sec(24, 55));
  AddRide(ended, "far", 0, 2, 1, Sec(24, 52), Sec(24, 54));
  World world(ended.Build());
  world.m_start = kPosA;
  world.m_utc = JourneyUtc(kTuesday, Sec(0, 20));
  TEST_EQUAL(world.FirstTripIds(world.Plan()), Ids({"1475"}), ());

  auto b = EmptyJourneyNetwork();
  b.AddStop({"further", "", Away(kPosA, 25 * 60)});
  b.AddStop({"D", "D", kPosD});
  AddRide(b, "further", 0, 0, 1, Sec(8, 0), Sec(8, 20));
  world.m_timetables.push_back(b.Build());
  TEST_EQUAL(world.FirstTripIds(world.Plan()), Ids({"1475", "further"}), ());
}

// The trip of Monday at 24:38 still runs on Tuesday, when its network is over.
UNIT_TEST(JourneyPlanner_ExpiredNetworkInTheMiddle)
{
  ms::LatLon const posE(43.65, 1.44), posF(43.65, 1.441);
  auto const middle = [&](uint8_t lastDay, uint32_t departureSec)
  {
    TimetableBuilder b;
    b.SetAgency("Test", "Etc/GMT-1");
    b.AddRoute({"1", "1", "Line 1"});
    auto const service = b.AddService("");
    for (uint8_t day = 13; day <= lastDay; ++day)
      b.AddServiceDate(service, Date{2026, 12, day});
    b.AddStop({"C", "C", kPosC});
    b.AddStop({"E", "E", posE});
    AddRide(b, "middle", 0, 0, 1, departureSec, departureSec + 720);
    return b.Build();
  };
  auto b = FarStops();
  auto const stopF = b.AddStop({"F", "F", posF});
  AddRide(b, "first", 0, kStopA, kStopB, Sec(0, 25), Sec(0, 33));
  AddRide(b, "last", 0, stopF, kStopD, Sec(1, 0), Sec(1, 10));
  AddRide(b, "slow", 0, kStopA, kStopD, Sec(0, 25), Sec(3, 0));

  World world(middle(15, Sec(24, 38)));
  world.m_timetables.push_back(b.Build());
  world.m_utc = JourneyUtc(kTuesday, Sec(0, 20));
  TEST_EQUAL(world.TripIds(world.Plan().m_journeys.at(0)), Ids({"first", "middle", "last"}), ());

  world.m_timetables[0] = middle(14, Sec(24, 38));
  auto const result = world.Plan();
  TEST_EQUAL(world.TripIds(result.m_journeys.at(0)), Ids({"first", "middle", "last"}), ());
  TEST(result.m_expired.empty(), ("Not near the ends"));

  // On Tuesday there is no trip any more.
  world.m_timetables[0] = middle(14, Sec(0, 38));
  TEST_EQUAL(world.FirstTripIds(world.Plan()), Ids({"slow"}), ());
}

struct ViaWorld : World
{
  // 2 minutes to the north of B.
  ms::LatLon m_via = Away(kPosB, 120);
  uint32_t m_toC = FakeWalkRouter::CrowSec(m_via, kPosC);

  explicit ViaWorld(Timetable tt) : World(std::move(tt)) { m_vias = {m_via}; }
};

UNIT_TEST(JourneyPlanner_Via)
{
  ViaWorld world(TwoLines({Sec(8, 13), Sec(8, 15), Sec(8, 20)}));
  TEST(world.m_toC > 120 && world.m_toC < 150, (world.m_toC));
  auto const result = world.Plan();
  TEST_EQUAL(result.m_journeys.size(), 1, ());
  Journey const & journey = result.m_journeys[0];
  TEST_EQUAL(world.TripIds(journey), Ids({"1", "2-20"}), ());
  TEST_EQUAL(journey.m_walks.size(), 3, ());
  JourneyWalk const & walk = journey.m_walks[1];
  TEST_EQUAL(walk.m_sec, 120 + world.m_toC, ());
  TEST_EQUAL(walk.m_vias, std::vector<size_t>{0}, ());
  TEST_EQUAL(walk.m_path, std::vector({kPosB, world.m_via, world.m_via, kPosC}), ());
  TEST(!walk.m_estimated, ());
  TEST(journey.m_walks[0].m_vias.empty() && journey.m_walks[2].m_vias.empty(), ());
}

// Two rides lead to the intermediate point much sooner than one, but only to wait there for the same trip.
UNIT_TEST(JourneyPlanner_ViaBestStartIsNotTheBestJourney)
{
  auto b = FarStops();
  AddRide(b, "slow", 0, kStopA, kStopC, Sec(8, 0), Sec(8, 30));
  AddRide(b, "fast-1", 1, kStopA, kStopD, Sec(8, 0), Sec(8, 5));
  AddRide(b, "fast-2", 1, kStopD, kStopC, Sec(8, 8), Sec(8, 15));
  AddRide(b, "on", 1, kStopC, kStopD, Sec(8, 40), Sec(8, 50));
  ViaWorld world(b.Build());
  auto const result = world.Plan();
  TEST_EQUAL(result.m_journeys.size(), 1, ());
  TEST_EQUAL(world.TripIds(result.m_journeys[0]), Ids({"slow", "on"}), ());
}

UNIT_TEST(JourneyPlanner_ViaArriveBy)
{
  auto b = FarStops();
  AddRide(b, "1-early", 0, kStopA, kStopB, Sec(7, 50), Sec(8, 0));
  AddRide(b, "1", 0, kStopA, kStopB, Sec(8, 0), Sec(8, 10));
  AddRide(b, "2-early", 1, kStopC, kStopD, Sec(8, 12), Sec(8, 22));
  AddRide(b, "2", 1, kStopC, kStopD, Sec(8, 16), Sec(8, 26));
  ViaWorld world(b.Build());
  world.m_kind = Kind::ArriveBy;
  world.m_utc = JourneyUtc(kTuesday, Sec(8, 29));
  auto result = world.Plan();
  TEST_EQUAL(world.TripIds(result.m_journeys.back()), Ids({"1", "2"}), ());
  world.m_utc = JourneyUtc(kTuesday, Sec(8, 28, 59));
  result = world.Plan();
  TEST_EQUAL(result.m_journeys.size(), 1, ());
  TEST_EQUAL(world.TripIds(result.m_journeys[0]), Ids({"1-early", "2-early"}), ());
  TEST_EQUAL(result.m_journeys[0].m_walks[1].m_vias, std::vector<size_t>{0}, ());
}

// The second part of the journey only runs much later, or ran much earlier.
UNIT_TEST(JourneyPlanner_ViaFarInTime)
{
  auto b = FarStops();
  AddRide(b, "1", 0, kStopA, kStopB, Sec(8, 0), Sec(8, 10));
  AddRide(b, "2", 1, kStopC, kStopD, Sec(20, 0), Sec(20, 10));
  ViaWorld world(b.Build());
  TEST_EQUAL(world.TripIds(world.Plan().m_journeys.at(0)), Ids({"1", "2"}), ());
  world.m_kind = Kind::ArriveBy;
  world.m_utc = JourneyUtc(kTuesday, Sec(20, 30));
  TEST_EQUAL(world.TripIds(world.Plan().m_journeys.at(0)), Ids({"1", "2"}), ());
}

// From the intermediate point, a slow trip leaves within two hours and an express after them.
UNIT_TEST(JourneyPlanner_ViaExpressAfterTheWindow)
{
  auto const make = [](bool withChange)
  {
    auto b = FarStops();
    AddRide(b, "1", 0, kStopA, kStopB, Sec(8, 0), Sec(8, 10));
    AddRide(b, "slow", 1, kStopC, kStopD, Sec(8, 30), Sec(14, 0));
    AddRide(b, "express", 0, kStopC, kStopD, Sec(10, 30), Sec(10, 50));
    if (withChange)
    {
      auto const stopE = b.AddStop({"E", "E", {43.65, 1.6}});
      AddRide(b, "change", 0, kStopC, stopE, Sec(8, 30), Sec(10, 30));
      AddRide(b, "changed", 1, stopE, kStopD, Sec(10, 38), Sec(10, 48));
    }
    return b.Build();
  };
  ViaWorld world(make(false));
  auto result = world.Plan();
  TEST_EQUAL(result.m_journeys.size(), 1, ());
  TEST_EQUAL(world.TripIds(result.m_journeys[0]), Ids({"1", "express"}), ());

  // It is no longer the first to arrive, but with a ride less, and still better than the slow one.
  world.m_timetables[0] = make(true);
  result = world.Plan();
  TEST_EQUAL(result.m_journeys.size(), 2, ());
  TEST_EQUAL(world.TripIds(result.m_journeys[0]), Ids({"1", "change", "changed"}), ());
  TEST_EQUAL(world.TripIds(result.m_journeys[1]), Ids({"1", "express"}), ());
}

// One trip leads to the intermediate point in the morning. The best way on is an express that leaves more than two
// hours later, and all the other journeys are in the evening.
UNIT_TEST(JourneyPlanner_ViaLongWaitThatArrivesFirst)
{
  auto b = FarStops();
  AddRide(b, "1", 0, kStopA, kStopB, Sec(8, 0), Sec(8, 10));
  AddRide(b, "slow", 1, kStopC, kStopD, Sec(8, 30), Sec(13, 0));
  AddRide(b, "express", 0, kStopC, kStopD, Sec(10, 30), Sec(12, 55));
  for (uint32_t const hour : {16, 18, 20})
  {
    AddRide(b, std::to_string(hour), 0, kStopA, kStopB, Sec(hour, 0), Sec(hour, 10));
    AddRide(b, std::to_string(hour) + "-on", 1, kStopC, kStopD, Sec(hour, 30), Sec(hour + 1, 0));
  }
  ViaWorld world(b.Build());
  world.m_utc = JourneyUtc(kTuesday, Sec(7, 30));
  auto const result = world.Plan();
  TEST_EQUAL(world.TripIds(result.m_journeys.at(0)), Ids({"1", "express"}), ());
  TEST_EQUAL(world.FirstTripIds(result), Ids({"1", "16", "18"}), ());
}

// Between 10:00 and 13:10, with a wait of nearly three hours. The direct trips are |others|, from departure to arrival.
Timetable WithLongWait(std::vector<std::pair<uint32_t, uint32_t>> const & others)
{
  auto b = FarStops();
  AddRide(b, "wait", 0, kStopA, kStopB, Sec(10, 0), Sec(10, 10));
  AddRide(b, "waited", 0, kStopB, kStopD, Sec(13, 0), Sec(13, 10));
  for (auto const & [departureSec, arrivalSec] : others)
    AddRide(b, std::to_string(departureSec / 60), 1, kStopA, kStopD, departureSec, arrivalSec);
  return b.Build();
}

UNIT_TEST(JourneyPlanner_LongWaitThatArrivesFirst)
{
  World world(WithLongWait({{Sec(10, 10), Sec(13, 11)}, {Sec(10, 20), Sec(13, 20)}, {Sec(10, 30), Sec(13, 30)}}));
  world.m_utc = JourneyUtc(kTuesday, Sec(9, 30));
  TEST_EQUAL(world.FirstTripIds(world.Plan()), Ids({"wait", "610", "620"}), ());
  // Leaves before, but does not arrive after.
  world.m_timetables[0] =
      WithLongWait({{Sec(9, 56), Sec(13, 10)}, {Sec(10, 20), Sec(13, 20)}, {Sec(10, 30), Sec(13, 30)}});
  TEST_EQUAL(world.FirstTripIds(world.Plan()), Ids({"596", "620", "630"}), ());
}

// Neither the first to arrive nor needed, but better in every way than a journey with a shorter wait.
UNIT_TEST(JourneyPlanner_LongWaitBetterThanAShortOne)
{
  auto b = FarStops();
  AddRide(b, "worse", 0, kStopA, kStopB, Sec(11, 20), Sec(12, 0));
  AddRide(b, "wait", 0, kStopA, kStopB, Sec(11, 40), Sec(11, 50));
  AddRide(b, "waited", 0, kStopB, kStopD, Sec(13, 55), Sec(14, 10));
  AddRide(b, "9:40", 1, kStopA, kStopD, Sec(9, 40), Sec(13, 5));
  AddRide(b, "15:00", 1, kStopA, kStopD, Sec(15, 0), Sec(15, 20));
  AddRide(b, "16:00", 1, kStopA, kStopD, Sec(16, 0), Sec(16, 20));
  World world(b.Build());
  world.m_utc = JourneyUtc(kTuesday, Sec(9, 30));
  TEST_EQUAL(world.FirstTripIds(world.Plan()), Ids({"9:40", "15:00", "16:00"}), ());
}

// Offered because it walks less, and there is nothing else.
UNIT_TEST(JourneyPlanner_LongWaitThatLeavesFirst)
{
  auto b = FarStops();
  auto const stop2 = b.AddStop({"A2", "A2", Away(kPosA, 900)});
  AddRide(b, "wait", 0, kStopA, kStopB, Sec(10, 0), Sec(10, 10));
  AddRide(b, "waited", 0, kStopB, kStopD, Sec(13, 0), Sec(13, 10));
  AddRide(b, "a2", 1, stop2, kStopD, Sec(10, 18), Sec(13, 5));
  World world(b.Build());
  world.m_utc = JourneyUtc(kTuesday, Sec(9, 30));
  TEST_EQUAL(world.FirstTripIds(world.Plan()), Ids({"wait", "a2"}), ());
}

UNIT_TEST(JourneyPlanner_LongWaitThatLeavesLast)
{
  World world(WithLongWait({{Sec(9, 59), Sec(13, 5)}, {Sec(9, 50), Sec(13, 0)}, {Sec(9, 40), Sec(12, 50)}}));
  world.m_kind = Kind::ArriveBy;
  world.m_utc = JourneyUtc(kTuesday, Sec(14, 0));
  TEST_EQUAL(world.FirstTripIds(world.Plan()), Ids({"590", "599", "wait"}), ());
  world.m_timetables[0] =
      WithLongWait({{Sec(10, 0), Sec(13, 14)}, {Sec(9, 50), Sec(13, 0)}, {Sec(9, 40), Sec(12, 50)}});
  TEST_EQUAL(world.FirstTripIds(world.Plan()), Ids({"580", "590", "600"}), ());
}

// Three slow trips lead to the intermediate point, and an express that leaves more than two hours after the request.
UNIT_TEST(JourneyPlanner_ExpressToVia)
{
  auto b = FarStops();
  for (uint32_t const minute : {10, 20, 30})
  {
    AddRide(b, "slow" + std::to_string(minute), 0, kStopA, kStopB, Sec(8, minute), Sec(12, minute));
    AddRide(b, "on" + std::to_string(minute), 1, kStopC, kStopD, Sec(12, minute + 9), Sec(12, minute + 20));
  }
  AddRide(b, "express", 1, kStopA, kStopB, Sec(10, 30), Sec(10, 50));
  AddRide(b, "on", 1, kStopC, kStopD, Sec(11, 0), Sec(11, 10));
  ViaWorld world(b.Build());
  world.m_utc = JourneyUtc(kTuesday, Sec(8, 0));
  auto const result = world.Plan();
  TEST_EQUAL(result.m_journeys.size(), 1, ());
  TEST_EQUAL(world.TripIds(result.m_journeys[0]), Ids({"express", "on"}), ());
}

// Three journeys by bus from the intermediate point are found first, but one leaves later and ends on foot.
UNIT_TEST(JourneyPlanner_ViaArriveByLeavesLast)
{
  auto b = FarStops();
  ms::LatLon const destination = Away(kPosB, 30 * 60);
  auto const stopE = b.AddStop({"E", "E", destination});
  for (uint32_t const minute : {0, 10, 20})
  {
    AddRide(b, "early" + std::to_string(minute), 0, kStopA, kStopB, Sec(8, minute + 10), Sec(10, minute));
    AddRide(b, "bus" + std::to_string(minute), 1, kStopB, stopE, Sec(10, minute + 5), Sec(10, minute + 10));
  }
  AddRide(b, "late", 0, kStopA, kStopB, Sec(9, 40), Sec(11, 20));
  World world(b.Build());
  world.m_vias = {kPosB};
  world.m_destination = destination;
  world.m_kind = Kind::ArriveBy;
  world.m_utc = JourneyUtc(kTuesday, Sec(12, 0));
  auto const result = world.Plan();
  TEST_EQUAL(world.TripIds(result.m_journeys.back()), Ids({"late"}), ());
}

// The wrong walk leads to the intermediate point, or leaves from it.
UNIT_TEST(JourneyPlanner_ViaLongerThanSaid)
{
  for (bool const toVia : {true, false})
  {
    ViaWorld world(TwoLines({Sec(8, 20), Sec(8, 40)}));
    world.m_walk.m_routes[toVia ? std::pair(kPosB, world.m_via) : std::pair(world.m_via, kPosC)] = 900;
    auto const result = world.Plan();
    TEST_EQUAL(result.m_journeys.size(), 1, ());
    TEST_EQUAL(world.TripIds(result.m_journeys[0]), Ids({"1", "2-40"}), ());
    TEST_EQUAL(result.m_journeys[0].m_walks[1].m_sec, 900 + (toVia ? world.m_toC : 120), ());
  }
}

UNIT_TEST(JourneyPlanner_ViasOnFoot)
{
  // Two points on the way to A, then two on the way from D.
  World world(Direct({Sec(8, 0)}));
  world.m_start = Away(kPosA, -500);
  world.m_vias = {Away(kPosA, -300), Away(kPosA, -100), Away(kPosD, 100), Away(kPosD, 250)};
  world.m_destination = Away(kPosD, 400);
  for (auto const kind : {Kind::DepartAt, Kind::ArriveBy})
  {
    world.m_kind = kind;
    world.m_utc = JourneyUtc(kTuesday, kind == Kind::DepartAt ? Sec(7, 30) : Sec(8, 45));
    auto const result = world.Plan();
    TEST_EQUAL(result.m_journeys.size(), 1, ());
    auto const & walks = result.m_journeys[0].m_walks;
    TEST_EQUAL(walks.size(), 2, ());
    TEST_EQUAL(walks[0].m_vias, std::vector<size_t>({0, 1}), ());
    TEST_EQUAL(walks[1].m_vias, std::vector<size_t>({2, 3}), ());
    // Each part is rounded up.
    TEST(walks[0].m_sec >= 500 && walks[0].m_sec <= 502, (walks[0].m_sec));
    TEST(walks[1].m_sec >= 400 && walks[1].m_sec <= 402, (walks[1].m_sec));
    TEST_EQUAL(walks[1].m_path.front(), kPosD, ());
    TEST_EQUAL(walks[1].m_path.back(), world.m_destination, ());
  }
}

// The walk through the first point counts in what can be caught.
UNIT_TEST(JourneyPlanner_ViaOnFootTakesTime)
{
  World world(Direct({Sec(8, 0), Sec(8, 1), Sec(8, 2), Sec(9, 0)}));
  world.m_start = Away(kPosA, -500);
  world.m_vias = {Away(kPosA, -100)};
  world.m_utc = JourneyUtc(kTuesday, Sec(7, 55));
  TEST_EQUAL(world.FirstTripIds(world.Plan()).at(0), "540", ());

  world.m_start = kPosA;
  world.m_destination = Away(kPosD, 500);
  world.m_vias = {Away(kPosD, 100)};
  world.m_kind = Kind::ArriveBy;
  world.m_utc = JourneyUtc(kTuesday, Sec(8, 28));
  TEST_LESS(world.Plan().m_journeys.at(0).m_arrivalUtc, JourneyUtc(kTuesday, 0), ("Only the day before"));
  world.m_utc = JourneyUtc(kTuesday, Sec(8, 29));
  TEST_EQUAL(world.FirstTripIds(world.Plan()).back(), "480", ());
}

// The start has a stop nearby, which turns out to be too far, but the first point is within a walk.
UNIT_TEST(JourneyPlanner_StartWithoutStopAfterAll)
{
  auto b = FarStops();
  auto const stopE = b.AddStop({"E", "E", {43.6, 1.46}});
  AddRide(b, "false", 0, stopE, kStopB, Sec(8, 0), Sec(8, 5));
  AddRide(b, "on", 1, kStopC, kStopD, Sec(8, 40), Sec(9, 0));
  World world(b.Build());
  world.m_start = {43.6, 1.4601};
  world.m_vias = {{43.6, 1.4405}};
  world.m_utc = JourneyUtc(kTuesday, Sec(7, 30));
  for (auto const & pos : {ms::LatLon{43.6, 1.46}, kPosB, kPosC})
    world.m_walk.m_routes[{world.m_start, pos}] = 2500;
  world.m_walk.m_walkTimes[{world.m_start, kPosB}] = world.m_walk.m_walkTimes[{world.m_start, kPosC}] = std::nullopt;
  auto result = world.Plan();
  TEST_EQUAL(result.m_status, Status::Ok, ());
  TEST_EQUAL(world.TripIds(result.m_journeys.at(0)), Ids({"on"}), ());

  // Nothing holds without the walk to the point.
  world.m_walk.m_routes[{world.m_start, world.m_vias[0]}] = 2500;
  result = world.Plan();
  TEST_EQUAL(result.m_status, Status::NoTimetable, ());
  TEST(result.m_journeys.empty(), ());
}

// The second point is 45 minutes away from D, the only stop around, but near enough to the points before and after it.
UNIT_TEST(JourneyPlanner_ViaWithoutStop)
{
  World world(Direct({Sec(8, 0)}));
  auto const fromD = [](int32_t minutes) { return Away(kPosD, minutes * 60); };
  world.m_vias = {fromD(10), fromD(45)};
  world.m_destination = fromD(8);
  auto result = world.Plan();
  TEST_EQUAL(result.m_journeys.size(), 1, ());
  JourneyWalk const & walk = result.m_journeys[0].m_walks.back();
  TEST_EQUAL(walk.m_vias, std::vector<size_t>({0, 1}), ());
  TEST_ALMOST_EQUAL_ABS(walk.m_sec, (10 + 35 + 37) * 60u, 2u, ());

  // Outside the maps.
  world.m_walk.m_routes[{world.m_vias[0], world.m_vias[1]}] = std::nullopt;
  TEST_EQUAL(world.Plan().m_status, Status::NoJourney, ("45.5 minutes with the detour of the estimate"));
  world.m_walk.m_routes.clear();

  world.m_walk.m_routes[{world.m_vias[0], world.m_vias[1]}] = FakeWalkRouter::kNoWay;
  TEST_EQUAL(world.Plan().m_status, Status::NoJourney, ());
  world.m_walk.m_routes.clear();

  world.m_destination = fromD(4);
  TEST_EQUAL(world.Plan().m_status, Status::NoJourney, ("41 minutes from the second point"));
}

UNIT_TEST(JourneyPlanner_TwoStepsAway)
{
  auto b = FarStops();
  AddRide(b, "there", 0, kStopA, kStopB, Sec(7, 10), Sec(7, 20));
  AddRide(b, "back", 0, kStopB, kStopA, Sec(7, 30), Sec(7, 40));
  World world(b.Build());
  world.m_start = Away(kPosA, -30);
  world.m_destination = Away(kPosA, 35);
  for (auto const kind : {Kind::DepartAt, Kind::ArriveBy})
  {
    world.m_kind = kind;
    world.m_utc = JourneyUtc(kTuesday, kind == Kind::DepartAt ? Sec(7, 0) : Sec(8, 0));
    auto const result = world.Plan();
    TEST_EQUAL(result.m_status, Status::Ok, ());
    TEST(result.m_walkOnly, ());
    TEST_EQUAL(result.m_walkOnly->m_sec, FakeWalkRouter::CrowSec(world.m_start, world.m_destination), ());
    TEST(result.m_journeys.empty(), ());
  }

  world.m_destination = world.m_start;
  auto const result = world.Plan();
  TEST(world.m_walk.m_routeCalls.empty(), ());
  TEST(result.m_walkOnly, ());
  TEST_EQUAL(result.m_walkOnly->m_sec, 0, ());
  TEST(result.m_journeys.empty(), ());
}

// Line 1 from A to D every ten minutes from 08:00 to 10:00, and line 2 once, at |rareSec|. Both take 20 minutes.
Timetable FrequentAndRare(uint32_t rareSec)
{
  auto b = FarStops();
  for (uint32_t sec = Sec(8, 0); sec <= Sec(10, 0); sec += 600)
    AddRide(b, "1-" + std::to_string((sec - Sec(8, 0)) / 60), 0, kStopA, kStopD, sec, sec + 1200);
  AddRide(b, "2", 1, kStopA, kStopD, rareSec, rareSec + 1200);
  return b.Build();
}

UNIT_TEST(JourneyPlanner_LeftOutLater)
{
  World world(FrequentAndRare(Sec(8, 25)));
  auto result = world.Plan();
  TEST_EQUAL(world.FirstTripIds(result), Ids({"1-0", "1-10", "2"}), ());
  TEST_EQUAL(result.m_leftOutUtc, JourneyUtc(kTuesday, Sec(8, 17)), ("two minutes and a margin before 08:20"));

  world.m_utc = *result.m_leftOutUtc;
  result = world.Plan();
  TEST_EQUAL(world.FirstTripIds(result), Ids({"1-20", "2", "1-30"}), ());
  TEST(!result.m_leftOutUtc, ("the next ones leave after all of them"));
}

UNIT_TEST(JourneyPlanner_LeftOutEarlier)
{
  World world(FrequentAndRare(Sec(9, 35)));
  world.m_kind = Kind::ArriveBy;
  world.m_utc = JourneyUtc(kTuesday, Sec(10, 23));
  auto result = world.Plan();
  TEST_EQUAL(world.FirstTripIds(result), Ids({"2", "1-110", "1-120"}), ());
  TEST_EQUAL(result.m_leftOutUtc, JourneyUtc(kTuesday, Sec(10, 3)), ("three minutes after 10:00"));

  world.m_utc = *result.m_leftOutUtc;
  result = world.Plan();
  TEST_EQUAL(world.FirstTripIds(result), Ids({"1-90", "2", "1-100"}), ());
  TEST(!result.m_leftOutUtc, ());
}

// Of two buses of line 1 that leave together, one gets there first with more walking. The other one is the first of the
// next ones, but asked again from when the first journey leaves, the answer could be the same for ever.
UNIT_TEST(JourneyPlanner_LeftOutTogetherWithOneShown)
{
  for (bool const isFirst : {true, false})
  {
    auto b = FarStops();
    auto const line3 = b.AddRoute({"3", "3", "Line 3"});
    auto const stopE = b.AddStop({"E", "E", Away(kPosD, -360)});
    uint32_t const sec = isFirst ? Sec(8, 0) : Sec(8, 40);
    AddRide(b, "1-short", 0, kStopA, stopE, sec, sec + 480);
    AddRide(b, "1-long", 0, kStopA, kStopD, sec, sec + 960);
    AddRide(b, "2", 1, kStopA, kStopD, Sec(8, 20), Sec(8, 30));
    AddRide(b, "3", line3, kStopA, kStopD, Sec(8, 25), Sec(8, 35));
    World world(b.Build());
    auto result = world.Plan();
    TEST_EQUAL(world.FirstTripIds(result), isFirst ? Ids({"1-short", "2", "3"}) : Ids({"2", "3", "1-short"}), ());
    TEST_EQUAL(result.m_leftOutUtc.has_value(), !isFirst, ());
    if (isFirst)
      continue;
    TEST_EQUAL(result.m_leftOutUtc, JourneyUtc(kTuesday, Sec(8, 37)), ());
    result = world.PlanNext(result);
    TEST(base::IsExist(world.FirstTripIds(result), "1-long"), ());
  }
}

// The bus of 08:00 may also be taken further, by who walks more.
UNIT_TEST(JourneyPlanner_LeftOutOnTheSameTrip)
{
  auto b = FarStops();
  auto const stopE = b.AddStop({"E", "E", Away(kPosA, 600)});
  b.AddTrip("1", "", 0, 0 /* service */,
            {{kStopA, Sec(8, 0), Sec(8, 0), false},
             {stopE, Sec(8, 14), Sec(8, 14), false},
             {kStopD, Sec(8, 20), Sec(8, 20), false}});
  AddRide(b, "2", 1, kStopA, kStopD, Sec(8, 30), Sec(8, 50));
  AddRide(b, "3", 0, kStopA, kStopD, Sec(8, 40), Sec(9, 0));
  World world(b.Build());
  auto const result = world.Plan();
  TEST_EQUAL(world.FirstTripIds(result), Ids({"1", "2", "3"}), ());
  TEST(!result.m_leftOutUtc, ());
}

UNIT_TEST(JourneyPlanner_LeftOutIsWorthTaking)
{
  // The last one of the evening waits all night as the two others do.
  World night(Night({Sec(7, 0), Sec(7, 10), Sec(7, 20)}));
  night.m_utc = JourneyUtc(kTuesday, Sec(23, 30));
  auto result = night.Plan();
  TEST_EQUAL(night.FirstTripIds(result), Ids({"evening0", "evening1", "420"}), ());
  TEST(!result.m_leftOutUtc, ());

  // Its stops are further from the ends than the ends are from each other.
  auto const end = Away(kPosA, 25 * 60);
  auto b = FarStops();
  auto const stopEnd = b.AddStop({"end", "", end});
  auto const before = b.AddStop({"before", "", Away(kPosA, -18 * 60)});
  auto const after = b.AddStop({"after", "", Away(end, 18 * 60)});
  AddRide(b, "1", 0, kStopA, stopEnd, Sec(8, 0), Sec(8, 5));
  AddRide(b, "far", 0, before, after, Sec(8, 30), Sec(8, 31));
  AddRide(b, "2", 0, kStopA, stopEnd, Sec(9, 0), Sec(9, 5));
  World world(b.Build());
  world.m_start = kPosA;
  world.m_destination = end;
  world.m_utc = JourneyUtc(kTuesday, Sec(7, 55));
  for (uint32_t const walkSec : {25 * 60, 35 * 60})
  {
    world.m_walk.m_routes[{kPosA, end}] = walkSec;
    result = world.Plan();
    TEST_EQUAL(world.FirstTripIds(result), Ids({"1", "2"}), (walkSec));
    TEST_EQUAL(result.m_walkOnly.has_value(), walkSec == 25 * 60, (walkSec));
    TEST(!result.m_leftOutUtc, (walkSec));
  }
}

// The last list goes on with the next day, or the day before.
UNIT_TEST(JourneyPlanner_NextInOrder)
{
  auto b = FarStops();
  auto const line3 = b.AddRoute({"3", "3", "Line 3"});
  auto const add = [&b](std::string const & id, RouteIdx line, uint32_t sec)
  { AddRide(b, id, line, kStopA, kStopD, sec, sec + 1200); };
  Ids all{"2", "3"};
  for (uint32_t minute = 0; minute <= 150; minute += 10)
  {
    all.push_back("1-" + std::to_string(minute));
    add(all.back(), 0, Sec(8, minute));
  }
  add("2", 1, Sec(9, 5));
  add("3", line3, Sec(9, 25));
  World world(b.Build());
  world.m_utc = JourneyUtc(kTuesday, Sec(7, 50));

  auto const test = [&](PlanResult result, std::vector<Ids> const & expected)
  {
    Ids seen;
    for (Ids const & ids : expected)
    {
      TEST_EQUAL(world.FirstTripIds(result), ids, ());
      size_t const left = all.size() - seen.size();
      size_t const added = std::ranges::count_if(ids, [&seen](auto const & id) { return !base::IsExist(seen, id); });
      TEST_GREATER_OR_EQUAL(added, std::min<size_t>(left, 2), (ids));
      std::ranges::copy_if(ids, std::back_inserter(seen),
                           [&seen](auto const & id) { return !base::IsExist(seen, id); });
      result = world.PlanNext(result);
    }
    TEST_EQUAL(seen.size(), all.size(), (seen));
  };

  auto result = world.Plan();
  test(result, {{"1-0", "1-10", "1-20"},
                {"1-30", "1-40", "1-50", "1-60", "2", "1-70"},
                {"1-80", "3", "1-90", "1-100", "1-110", "1-120"},
                {"1-130", "1-140", "1-150"},
                {"1-0", "1-10", "1-20", "1-30", "1-40", "1-50"}});

  world.m_kind = Kind::ArriveBy;
  world.m_inOrder = false;
  world.m_utc = JourneyUtc(kTuesday, Sec(11, 0));
  result = world.Plan();
  test(result, {{"1-130", "1-140", "1-150"},
                {"1-80", "3", "1-90", "1-100", "1-110", "1-120"},
                {"1-30", "1-40", "1-50", "1-60", "2", "1-70"},
                {"1-0", "1-10", "1-20"}});
}

// Less to walk makes up for a longer ride: a bus may leave before a metro and arrive after it.
UNIT_TEST(JourneyPlanner_NextOfUnequalLengths)
{
  auto b = FarStops();
  auto const stopE = b.AddStop({"E", "E", Away(kPosA, 660)});
  auto const stopF = b.AddStop({"F", "F", Away(kPosD, -600)});
  Ids all;
  for (uint32_t minute = 0; minute < 4 * 60; minute += 20)
  {
    all.push_back("metro" + std::to_string(minute));
    AddRide(b, all.back(), 0, stopE, stopF, Sec(8, minute), Sec(8, minute + 4));
  }
  for (uint32_t minute = 35; minute < 4 * 60; minute += 60)
  {
    all.push_back("bus" + std::to_string(minute));
    AddRide(b, all.back(), 1, kStopA, kStopD, Sec(8, minute), Sec(8, minute + 44));
  }
  std::ranges::sort(all);
  World world(b.Build());

  for (auto const kind : {Kind::DepartAt, Kind::ArriveBy})
  {
    // Whichever minute the pages start from.
    for (uint32_t minute = 0; minute < 60; minute += 5)
    {
      world.m_kind = kind;
      world.m_inOrder = false;
      world.m_utc = JourneyUtc(kTuesday, kind == Kind::ArriveBy ? Sec(13, minute) : Sec(6, minute));
      Ids seen;
      auto const isSameDay = [](Journey const & journey)
      {
        return journey.m_departureUtc > JourneyUtc(kTuesday, Sec(5, 0)) &&
               journey.m_departureUtc < JourneyUtc(kTuesday, Sec(14, 0));
      };
      bool isLast = false;
      for (auto result = world.Plan(); !isLast; result = world.PlanNext(result))
      {
        isLast = !std::ranges::all_of(result.m_journeys, isSameDay);
        for (Journey const & journey : result.m_journeys)
          if (isSameDay(journey))
            seen.push_back(world.TripId(journey.m_rides[0]));
      }
      std::ranges::sort(seen);
      auto const repeated = std::ranges::unique(seen);
      seen.erase(repeated.begin(), repeated.end());
      TEST_EQUAL(seen, all, (kind == Kind::ArriveBy, minute));
    }
  }
}

// Two of the three journeys of the first two hours are on the same bus, for who walks more or less at the end.
UNIT_TEST(JourneyPlanner_NextOnOtherTrips)
{
  auto b = FarStops();
  auto const stopE = b.AddStop({"E", "E", Away(kPosA, 600)});
  b.AddTrip("1", "", 0, 0 /* service */,
            {{kStopA, Sec(8, 0), Sec(8, 0), false},
             {stopE, Sec(8, 14), Sec(8, 14), false},
             {kStopD, Sec(8, 20), Sec(8, 20), false}});
  AddRide(b, "2", 1, kStopA, kStopD, Sec(8, 30), Sec(8, 50));
  AddRide(b, "3", 0, kStopA, kStopD, Sec(10, 0), Sec(10, 20));
  World world(b.Build());
  world.m_utc = JourneyUtc(kTuesday, Sec(7, 50));
  world.m_inOrder = true;
  TEST_EQUAL(world.FirstTripIds(world.Plan()), Ids({"1", "2", "3"}), ());
}

UNIT_TEST(JourneyPlanner_NextAfterLongWaits)
{
  World world(Night({Sec(7, 0), Sec(7, 10), Sec(7, 20), Sec(7, 30)}));
  world.m_utc = JourneyUtc(kTuesday, Sec(23, 30));
  world.m_inOrder = true;
  TEST_EQUAL(world.FirstTripIds(world.Plan()), Ids({"420", "430", "440", "450"}), ());
  world.m_timetables[0] = Night({Sec(7, 0), Sec(7, 10)});
  TEST_EQUAL(world.FirstTripIds(world.Plan()), Ids({"evening0", "420", "430"}), ("the place left"));
}

// The walk of |walkSec| from one end of a line to the other, which takes 5 minutes from |departureSec|.
struct ShortLine
{
  ms::LatLon m_end;
  World m_world;

  ShortLine(int32_t walkSec, uint32_t departureSec) : m_end(Away(kPosA, walkSec)), m_world(Make(m_end, departureSec))
  {
    m_world.m_start = kPosA;
    m_world.m_destination = m_end;
  }

  static Timetable Make(ms::LatLon const & end, uint32_t departureSec)
  {
    auto b = FarStops();
    auto const stop = b.AddStop({"end", "", end});
    AddRide(b, "bus", 0, kStopA, stop, departureSec, departureSec + 300);
    return b.Build();
  }

  bool RoutesTheWalk() const
  {
    auto const & calls = m_world.m_walk.m_routeCalls;
    return std::ranges::find(calls, FakeWalkRouter::Way(kPosA, m_end)) != calls.end();
  }
};

UNIT_TEST(JourneyPlanner_WalkOnly)
{
  {
    // Under half an hour.
    ShortLine line(25 * 60, Sec(7, 1));
    auto const result = line.m_world.Plan();
    TEST_EQUAL(result.m_journeys.size(), 1, ());
    TEST(result.m_walkOnly, ());
    TEST_EQUAL(result.m_walkOnly->m_sec, 25 * 60, ());
    TEST_EQUAL(result.m_walkOnly->m_points, std::vector({kPosA, line.m_end}), ());
  }
  {
    // Slower than the bus.
    ShortLine line(50 * 60, Sec(7, 1));
    auto const result = line.m_world.Plan();
    TEST_EQUAL(result.m_journeys.size(), 1, ());
    TEST(!result.m_walkOnly, ());
    TEST(!line.RoutesTheWalk(), ());
  }
  {
    // There before the bus, or so it seems.
    ShortLine line(50 * 60, Sec(8, 0));
    TEST(line.m_world.Plan().m_walkOnly, ());
    line.m_world.m_walk.m_routes[{kPosA, line.m_end}] = 66 * 60;
    auto const result = line.m_world.Plan();
    TEST(!result.m_walkOnly, ());
    TEST(line.RoutesTheWalk(), ());
    TEST_EQUAL(result.m_journeys.size(), 1, ());
  }
  {
    // Leaves after the bus.
    ShortLine line(50 * 60, Sec(8, 0));
    line.m_world.m_kind = Kind::ArriveBy;
    line.m_world.m_utc = JourneyUtc(kTuesday, Sec(8, 51));
    TEST(line.m_world.Plan().m_walkOnly, ());
    line.m_world.m_utc = JourneyUtc(kTuesday, Sec(8, 49));
    TEST(!line.m_world.Plan().m_walkOnly, ());
    TEST(!line.RoutesTheWalk(), ());
  }
  {
    // Outside the maps.
    ShortLine line(25 * 60, Sec(7, 1));
    line.m_world.m_walk.m_routes[{kPosA, line.m_end}] = std::nullopt;
    TEST(!line.m_world.Plan().m_walkOnly, ());
  }
}

UNIT_TEST(JourneyPlanner_LongestWalkOnly)
{
  auto constexpr kTwoHours = 2 * 3600;
  for (auto const kind : {Kind::DepartAt, Kind::ArriveBy})
  {
    ShortLine asLong(kTwoHours, Sec(12, 0)), longer(kTwoHours + 1, Sec(12, 0));
    for (World * world : {&asLong.m_world, &longer.m_world})
    {
      world->m_kind = kind;
      world->m_utc = JourneyUtc(kTuesday, kind == Kind::DepartAt ? Sec(7, 0) : Sec(17, 0));
    }
    auto result = asLong.m_world.Plan();
    TEST_EQUAL(result.m_journeys.size(), 1, ());
    TEST(result.m_walkOnly, ());
    TEST_EQUAL(result.m_walkOnly->m_sec, kTwoHours, ());
    TEST(base::IsExist(asLong.m_world.m_walk.m_routeLimits, kTwoHours), ());

    // By the streets, then as the crow flies.
    asLong.m_world.m_walk.m_routes[{kPosA, asLong.m_end}] = kTwoHours + 1;
    TEST(!asLong.m_world.Plan().m_walkOnly, ());
    TEST(asLong.RoutesTheWalk(), ());
    result = longer.m_world.Plan();
    TEST_EQUAL(result.m_journeys.size(), 1, ());
    TEST(!result.m_walkOnly, ());
    TEST(!longer.RoutesTheWalk(), ());

    // In two parts, together.
    ShortLine inTwo(7000, Sec(12, 0));
    auto const via = Away(kPosA, 600);
    inTwo.m_world.m_kind = kind;
    inTwo.m_world.m_utc = asLong.m_world.m_utc;
    inTwo.m_world.m_vias = {via};
    for (uint32_t const sec : {6600, 6601})
    {
      inTwo.m_world.m_walk.m_routes[{via, inTwo.m_end}] = sec;
      result = inTwo.m_world.Plan();
      TEST(!result.m_journeys.empty(), ());
      TEST_EQUAL(result.m_walkOnly.has_value(), sec == 6600, ());
      TEST(base::IsExist(inTwo.m_world.m_walk.m_routeLimits, 6600), ("What the first part leaves"));
    }

    // The last part is already known, from the search for legs on foot.
    auto const lastVia = Away(kPosA, 6400);
    inTwo.m_world.m_vias = {lastVia};
    for (uint32_t const sec : {5200, 5201})
    {
      inTwo.m_world.m_walk.m_routes = {{{kPosA, lastVia}, sec}, {{lastVia, inTwo.m_end}, 2000}};
      TEST_EQUAL(inTwo.m_world.Plan().m_walkOnly.has_value(), sec == 5200, ());
    }

    // Too long for a leg between two rides, not for the whole way.
    auto b = FarStops();
    auto const stopVia = b.AddStop({"via", "", via});
    AddRide(b, "bus", 0, kStopA, stopVia, Sec(12, 0), Sec(12, 5));
    AddRide(b, "bus-on", 0, stopVia, b.AddStop({"end", "", inTwo.m_end}), Sec(12, 10), Sec(12, 15));
    inTwo.m_world.m_timetables[0] = b.Build();
    inTwo.m_world.m_vias = {via};
    inTwo.m_world.m_walk.m_routes = {{{kPosA, via}, 2401}, {{via, inTwo.m_end}, 4799}};
    result = inTwo.m_world.Plan();
    TEST_EQUAL(inTwo.m_world.FirstTripIds(result), Ids({"bus"}), ());
    TEST(result.m_walkOnly, ());
  }
}

// What looks like a short walk goes round a mountain.
UNIT_TEST(JourneyPlanner_NeitherJourneyNorWalk)
{
  ShortLine line(25 * 60, Sec(7, 1));
  line.m_world.m_utc = JourneyUtc(Date{2026, 12, 18}, Sec(12, 0));
  line.m_world.m_walk.m_routes[{kPosA, line.m_end}] = 2 * 3600 + 1;
  auto const result = line.m_world.Plan();
  TEST_EQUAL(result.m_status, Status::NoJourney, ());
  TEST(result.m_journeys.empty() && !result.m_walkOnly, ());

  // Even when the walk looks faster than all the journeys, it is not looked for again.
  ShortLine late(25 * 60, Sec(12, 0));
  late.m_world.m_walk.m_routes[{kPosA, late.m_end}] = 2 * 3600 + 1;
  TEST(!late.m_world.Plan().m_walkOnly, ());
}

UNIT_TEST(JourneyPlanner_NothingButTheWalk)
{
  for (auto const kind : {Kind::DepartAt, Kind::ArriveBy})
  {
    for (int32_t const walkSec : {25 * 60, 35 * 60, 60 * 60, 2 * 3600, 2 * 3600 + 1})
    {
      ShortLine line(walkSec, Sec(7, 1));
      line.m_world.m_kind = kind;
      // After the last trip, or before the first one.
      line.m_world.m_utc = JourneyUtc(kind == Kind::DepartAt ? Date{2026, 12, 18} : kMonday,
                                      kind == Kind::DepartAt ? Sec(12, 0) : Sec(6, 0));
      auto const result = line.m_world.Plan();
      TEST(result.m_journeys.empty(), ());
      bool const isShort = walkSec <= 2 * 3600;
      TEST_EQUAL(result.m_status, isShort ? Status::Ok : Status::NoJourney, (walkSec));
      TEST_EQUAL(result.m_walkOnly.has_value(), isShort, (walkSec));
      TEST_EQUAL(line.RoutesTheWalk(), isShort, (walkSec));
    }
  }

  // Longer by the streets.
  ShortLine line(60 * 60, Sec(7, 1));
  line.m_world.m_utc = JourneyUtc(Date{2026, 12, 18}, Sec(12, 0));
  line.m_world.m_walk.m_routes[{kPosA, line.m_end}] = 2 * 3600 + 1;
  TEST_EQUAL(line.m_world.Plan().m_status, Status::NoJourney, ());
}

// The only stop near the start turns out to be too far.
UNIT_TEST(JourneyPlanner_NoTimetableWithoutTheWalk)
{
  ShortLine line(25 * 60, Sec(8, 0));
  line.m_world.m_start = Away(kPosA, -60);
  line.m_world.m_walk.m_routes[{line.m_world.m_start, kPosA}] = 2500;
  line.m_world.m_walk.m_walkTimes[{line.m_world.m_start, line.m_end}] = std::nullopt;
  auto const result = line.m_world.Plan();
  TEST_EQUAL(result.m_status, Status::NoTimetable, ());
  TEST(result.m_journeys.empty() && !result.m_walkOnly, ());
}

UNIT_TEST(JourneyPlanner_Cancelled)
{
  auto const isCancelled = [](PlanResult const & result)
  {
    return result.m_status == Status::Cancelled && result.m_journeys.empty() && !result.m_walkOnly &&
           result.m_expired.empty();
  };
  struct RepeatedSearch : ViaWorld
  {
    RepeatedSearch() : ViaWorld(TwoLines({Sec(8, 13), Sec(8, 20), Sec(8, 40)}))
    {
      m_walk.m_routes[{m_via, kPosC}] = 900;
    }
  };
  size_t callCount = 0;
  {
    RepeatedSearch world;
    world.m_walk.m_onCall = [&](size_t) { ++callCount; };
    TEST_EQUAL(world.Plan().m_status, Status::Ok, ());
    TEST_GREATER(callCount, 5, ());
  }
  for (size_t i = 0; i <= callCount; ++i)
  {
    RepeatedSearch world;
    if (i == 0)
      world.m_cancellable.Cancel();
    size_t last = 0;
    world.m_walk.m_onCall = [&](size_t call)
    {
      last = call;
      if (call == i)
        world.m_cancellable.Cancel();
    };
    TEST(isCancelled(world.Plan()), (i));
    TEST_EQUAL(last, i, ("Nothing is asked once cancelled"));
  }

  // During the searches.
  size_t offsetCount = 0;
  {
    RepeatedSearch world;
    world.m_offset = [&](std::string const &, int64_t)
    {
      ++offsetCount;
      return 3600;
    };
    TEST_EQUAL(world.Plan().m_status, Status::Ok, ());
  }
  for (size_t i = 1; i <= offsetCount; ++i)
  {
    RepeatedSearch world;
    size_t calls = 0;
    world.m_offset = [&](std::string const &, int64_t)
    {
      if (++calls == i)
        world.m_cancellable.Cancel();
      return 3600;
    };
    TEST(isCancelled(world.Plan()), (i, offsetCount));
  }
}
}  // namespace journey_planner_tests

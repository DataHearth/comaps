#include "timetable/journey_choice.hpp"

#include "timetable/timetable.hpp"

#include <algorithm>
#include <cstdint>
#include <iterator>
#include <tuple>
#include <utility>

namespace timetable
{
namespace
{
int64_t constexpr kTransferPenaltySec = 300;
int64_t constexpr kFreeWalkMinutes = 10;
int64_t constexpr kWalkMinutePenaltySec = 60;

struct JourneyOption
{
  size_t m_index;
  int64_t m_departureUtc, m_arrivalUtc;
  int64_t m_rides, m_walkMinutes;

  bool IsAsGoodAs(JourneyOption const & other) const
  {
    return m_departureUtc >= other.m_departureUtc && m_arrivalUtc <= other.m_arrivalUtc && m_rides <= other.m_rides &&
           m_walkMinutes <= other.m_walkMinutes;
  }

  // The lowest is the best.
  int64_t TimeKey(JourneyTime::Kind kind) const
  {
    return kind == JourneyTime::Kind::ArriveBy ? -m_departureUtc : m_arrivalUtc;
  }

  int64_t Mark(JourneyTime::Kind kind) const
  {
    return TimeKey(kind) + kTransferPenaltySec * std::max<int64_t>(0, m_rides - 1) +
           kWalkMinutePenaltySec * std::max<int64_t>(0, m_walkMinutes - kFreeWalkMinutes);
  }
};

std::vector<JourneyOption> NonDominated(std::vector<Journey> const & journeys)
{
  std::vector<JourneyOption> all;
  all.reserve(journeys.size());
  for (Journey const & journey : journeys)
    all.push_back({all.size(), journey.m_departureUtc, journey.m_arrivalUtc,
                   static_cast<int64_t>(journey.m_rides.size()), journey.WalkMinutes()});

  std::vector<JourneyOption> kept;
  std::ranges::copy_if(all, std::back_inserter(kept), [&all](JourneyOption const & option)
  {
    return std::ranges::none_of(all, [&option](JourneyOption const & other)
    { return other.IsAsGoodAs(option) && (!option.IsAsGoodAs(other) || other.m_index < option.m_index); });
  });
  return kept;
}

bool TakeSameLines(Journey const & a, Journey const & b, std::vector<JourneySource> const & sources)
{
  auto const lineOf = [&sources](JourneyRide const & ride)
  {
    // Trips of several routes may share a pattern.
    Timetable const & tt = *sources[ride.m_network].m_timetable;
    return std::pair(ride.m_network, tt.TripsOf(ride.m_pattern)[ride.m_tripInPattern].m_route);
  };
  return std::ranges::equal(a.m_rides, b.m_rides, {}, lineOf, lineOf);
}

bool TakeSameTrips(Journey const & a, Journey const & b)
{
  auto const tripOf = [](JourneyRide const & ride)
  { return std::tuple(ride.m_network, ride.m_serviceDate, ride.m_pattern, ride.m_tripInPattern); };
  return std::ranges::equal(a.m_rides, b.m_rides, {}, tripOf, tripOf);
}
}  // namespace

std::vector<Journey> ChooseJourneys(std::vector<Journey> candidates, JourneyTime::Kind kind,
                                    std::vector<JourneySource> const & sources, size_t count)
{
  auto ranked = NonDominated(candidates);
  if (ranked.empty())
    return {};

  // With equal marks, the shortest.
  std::ranges::sort(ranked, {}, [kind](JourneyOption const & o)
  { return std::tuple(o.Mark(kind), o.m_arrivalUtc - o.m_departureUtc, o.m_rides, o.m_walkMinutes); });
  auto const first = std::ranges::min_element(ranked, {}, [kind](JourneyOption const & o) { return o.TimeKey(kind); });
  std::rotate(ranked.begin(), first, first + 1);

  std::vector<JourneyOption> chosen;
  // Moves options from |ranked|, the best first, unless |isLike| holds with one that is already chosen.
  auto const chooseUnless = [&](auto && isLike)
  {
    std::vector<JourneyOption> left;
    for (JourneyOption const & option : ranked)
    {
      bool const isTaken = chosen.size() < count && std::ranges::none_of(chosen, [&](JourneyOption const & other)
      { return isLike(candidates[option.m_index], candidates[other.m_index]); });
      (isTaken ? chosen : left).push_back(option);
    }
    ranked = std::move(left);
  };
  chooseUnless([&sources](Journey const & a, Journey const & b) { return TakeSameLines(a, b, sources); });
  chooseUnless(TakeSameTrips);
  chooseUnless([](Journey const &, Journey const &) { return false; });

  std::ranges::sort(chosen, {}, [](JourneyOption const & o)
  { return std::tuple(o.m_departureUtc, o.m_arrivalUtc, o.m_rides, o.m_walkMinutes); });
  std::vector<Journey> result;
  for (JourneyOption const & option : chosen)
    result.push_back(std::move(candidates[option.m_index]));
  return result;
}
}  // namespace timetable

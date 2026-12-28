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

  // Unlike Mark(), it does not depend on the time of the request, and all of the walk counts.
  int64_t Cost() const
  {
    return m_arrivalUtc - m_departureUtc + kTransferPenaltySec * m_rides + kWalkMinutePenaltySec * m_walkMinutes;
  }

  bool Beats(JourneyOption const & other) const
  {
    return m_departureUtc >= other.m_departureUtc && m_arrivalUtc <= other.m_arrivalUtc && Cost() < other.Cost();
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

std::vector<Journey> SortedByDeparture(std::vector<JourneyOption> options, std::vector<Journey> & journeys)
{
  std::ranges::sort(options, {}, [](JourneyOption const & o)
  { return std::tuple(o.m_departureUtc, o.m_arrivalUtc, o.m_rides, o.m_walkMinutes); });
  std::vector<Journey> result;
  for (JourneyOption const & option : options)
    result.push_back(std::move(journeys[option.m_index]));
  return result;
}

// One of those with the best time is always left: what beats it has that time too.
std::vector<JourneyOption> Unbeaten(std::vector<JourneyOption> const & options)
{
  std::vector<JourneyOption> kept;
  std::ranges::copy_if(options, std::back_inserter(kept), [&options](JourneyOption const & option)
  { return std::ranges::none_of(options, [&option](JourneyOption const & other) { return other.Beats(option); }); });
  return kept;
}

// Those that nothing beats, the best first. With equal marks, the shortest.
std::vector<JourneyOption> Ranked(std::vector<Journey> const & candidates, JourneyTime::Kind kind)
{
  auto ranked = Unbeaten(NonDominated(candidates));
  std::ranges::sort(ranked, {}, [kind](JourneyOption const & o)
  { return std::tuple(o.Mark(kind), o.m_arrivalUtc - o.m_departureUtc, o.m_rides, o.m_walkMinutes); });
  return ranked;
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
}  // namespace

std::vector<Journey> ChooseJourneys(std::vector<Journey> candidates, JourneyTime::Kind kind,
                                    std::vector<JourneySource> const & sources, size_t count,
                                    std::function<bool(Journey const &)> const & isLastResort)
{
  auto ranked = Ranked(candidates, kind);
  if (ranked.empty() || count == 0)
    return {};

  auto const timeKey = [kind](JourneyOption const & o) { return o.TimeKey(kind); };
  auto const isOther = [&](JourneyOption const & o) { return !isLastResort || !isLastResort(candidates[o.m_index]); };

  std::vector<JourneyOption> chosen;
  auto const choose = [&](auto it)
  {
    chosen.push_back(*it);
    ranked.erase(it);
  };

  std::vector<JourneyOption> lastResorts;
  auto const bestOther =
      std::ranges::min_element(ranked, {}, [&](JourneyOption const & o) { return std::pair(!isOther(o), timeKey(o)); });
  if (isOther(*bestOther))
  {
    int64_t const bestOtherKey = timeKey(*bestOther);
    if (count > 1)
      choose(bestOther);
    auto const rest = std::ranges::stable_partition(
        ranked, [&](JourneyOption const & o) { return isOther(o) || timeKey(o) < bestOtherKey; });
    lastResorts.assign(rest.begin(), rest.end());
    ranked.erase(rest.begin(), rest.end());
  }
  auto const best = std::ranges::min_element(ranked, {}, timeKey);
  if (best != ranked.end() && (chosen.empty() || timeKey(*best) < timeKey(chosen[0])))
    choose(best);

  auto const chooseFrom = [&](std::vector<JourneyOption> options)
  {
    // Moves some of |options|, the best first, unless |isLike| holds with one that is already chosen.
    auto const chooseUnless = [&](auto && isLike)
    {
      std::vector<JourneyOption> left;
      for (JourneyOption const & option : options)
      {
        bool const isTaken = chosen.size() < count && std::ranges::none_of(chosen, [&](JourneyOption const & other)
        { return isLike(candidates[option.m_index], candidates[other.m_index]); });
        (isTaken ? chosen : left).push_back(option);
      }
      options = std::move(left);
    };
    chooseUnless([&sources](Journey const & a, Journey const & b) { return TakeSameLines(a, b, sources); });
    chooseUnless(TakeSameTrips);
    chooseUnless([](Journey const &, Journey const &) { return false; });
  };
  chooseFrom(std::move(ranked));
  chooseFrom(std::move(lastResorts));

  return SortedByDeparture(std::move(chosen), candidates);
}

std::vector<Journey> ChooseNextJourneys(std::vector<Journey> candidates, JourneyTime::Kind kind, size_t count,
                                        std::function<bool(Journey const &)> const & isLastResort)
{
  std::vector<JourneyOption> chosen;
  for (JourneyOption const & option : Ranked(candidates, kind))
    if (std::ranges::none_of(chosen, [&](JourneyOption const & other)
    { return TakeSameTrips(candidates[option.m_index], candidates[other.m_index]); }))
      chosen.push_back(option);

  std::ranges::stable_sort(chosen, {}, [&](JourneyOption const & o)
  {
    return std::pair(isLastResort && isLastResort(candidates[o.m_index]),
                     kind == JourneyTime::Kind::ArriveBy ? -o.m_arrivalUtc : o.m_departureUtc);
  });
  chosen.resize(std::min(count, chosen.size()));
  return SortedByDeparture(std::move(chosen), candidates);
}

bool TakeSameTrips(Journey const & a, Journey const & b)
{
  auto const tripOf = [](JourneyRide const & ride)
  { return std::tuple(ride.m_network, ride.m_serviceDate, ride.m_pattern, ride.m_tripInPattern); };
  return std::ranges::equal(a.m_rides, b.m_rides, {}, tripOf, tripOf);
}

std::vector<Journey> LeaveOutDominated(std::vector<Journey> journeys)
{
  return SortedByDeparture(NonDominated(journeys), journeys);
}
}  // namespace timetable

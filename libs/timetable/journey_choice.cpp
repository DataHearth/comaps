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

// Network, route, stop to board and stop to alight of each ride.
using Proposal = std::vector<std::tuple<uint32_t, RouteIdx, StopIdx, StopIdx>>;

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

Proposal ProposalOf(Journey const & journey, std::vector<JourneySource> const & sources)
{
  Proposal proposal;
  for (JourneyRide const & ride : journey.m_rides)
  {
    Timetable const & tt = *sources[ride.m_network].m_timetable;
    auto const pattern = tt.Pattern(ride.m_pattern);
    // Trips of several routes may share a pattern.
    RouteIdx const route = tt.TripsOf(ride.m_pattern)[ride.m_tripInPattern].m_route;
    proposal.emplace_back(ride.m_network, route, pattern[ride.m_boardPos].m_stop, pattern[ride.m_alightPos].m_stop);
  }
  return proposal;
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

  std::vector<JourneyOption> chosen, furtherDepartures;
  std::vector<Proposal> proposals;
  for (JourneyOption const & option : ranked)
  {
    if (chosen.size() == count)
      break;
    auto proposal = ProposalOf(candidates[option.m_index], sources);
    if (std::ranges::find(proposals, proposal) != proposals.end())
    {
      furtherDepartures.push_back(option);
      continue;
    }
    proposals.push_back(std::move(proposal));
    chosen.push_back(option);
  }
  auto const missing = std::min(count - chosen.size(), furtherDepartures.size());
  chosen.insert(chosen.end(), furtherDepartures.begin(), furtherDepartures.begin() + missing);

  std::ranges::sort(chosen, {}, [](JourneyOption const & o)
  { return std::tuple(o.m_departureUtc, o.m_arrivalUtc, o.m_rides, o.m_walkMinutes); });
  std::vector<Journey> result;
  for (JourneyOption const & option : chosen)
    result.push_back(std::move(candidates[option.m_index]));
  return result;
}
}  // namespace timetable

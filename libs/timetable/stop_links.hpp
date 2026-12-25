#pragma once

#include "timetable/journey.hpp"
#include "timetable/timetable.hpp"

#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace timetable
{
// Spare time to board, on top of the walk.
inline constexpr uint32_t kBoardingMarginSec = 60;

inline constexpr uint32_t kMaxLinkWalkSec = 600;

// |distanceM| is as the crow flies.
uint32_t EstimateWalkSec(double distanceM);

struct StopLink
{
  StopRef m_to;
  // Estimated from the distance as the crow flies.
  uint32_t m_walkSec;
  // From getting off to being able to board: the walk plus the margin.
  uint32_t m_connectionSec;
};

// Real walking times found since: they replace the estimate. nullopt: no longer a link.
using WalkOverrides = std::map<std::pair<StopRef, StopRef>, std::optional<uint32_t>>;

// Transfers on foot between the stops of all networks. Only stops where a trip calls have links.
class StopLinks
{
public:
  // StopRef::m_network is an index in |timetables|.
  explicit StopLinks(std::vector<Timetable const *> const & timetables);

  // The other stops within reach, without |stop| itself.
  std::span<StopLink const> From(StopRef stop) const;
  // From getting off to being able to board at the same stop.
  uint32_t SameStopSec(StopRef stop) const;

private:
  // Links of stop s of network n are m_links[m_linkBegin[i] .. m_linkBegin[i + 1]), where i = m_firstStop[n] + s.
  std::vector<uint32_t> m_firstStop;
  std::vector<uint32_t> m_linkBegin;
  std::vector<StopLink> m_links;
};
}  // namespace timetable

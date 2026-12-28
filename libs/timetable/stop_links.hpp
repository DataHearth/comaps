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

// Of the pedestrian router.
inline constexpr double kWalkMetersPerSec = 5000.0 / 3600;

// |distanceM| is as the crow flies.
uint32_t EstimateWalkSec(double distanceM);

struct StopLink
{
  StopRef m_to;
  // Estimated from the distance as the crow flies, but no longer than m_connectionSec.
  uint32_t m_walkSec;
  // From getting off to being able to board: the time published by the operator, else the walk plus the margin.
  uint32_t m_connectionSec;
  bool m_isPublished = false;
};

// Real walking times found since: they replace the estimate, but not the m_connectionSec of a published link. nullopt:
// no longer a link, unless it is published.
using WalkOverrides = std::map<std::pair<StopRef, StopRef>, std::optional<uint32_t>>;

// Transfers on foot between the stops of all networks. Only stops where a trip calls have links. What an operator
// publishes for two stops wins over their distance: it knows the corridors.
class StopLinks
{
public:
  // StopRef::m_network is an index in |timetables|.
  explicit StopLinks(std::vector<Timetable const *> const & timetables);

  // The other stops within reach, without |stop| itself. Sorted by m_to.
  std::span<StopLink const> From(StopRef stop) const;
  // nullptr when |to| is not one of From(from).
  StopLink const * Between(StopRef from, StopRef to) const;
  // From getting off to being able to board at the same stop. nullopt: the operator forbids it.
  std::optional<uint32_t> SameStopSec(StopRef stop) const;
  // Of all links.
  uint32_t LongestWalkSec() const { return m_longestWalkSec; }

private:
  uint32_t IndexOf(StopRef stop) const { return m_firstStop[stop.m_network] + stop.m_stop; }

  // Links of stop s of network n are m_links[m_linkBegin[i] .. m_linkBegin[i + 1]), where i = m_firstStop[n] + s.
  std::vector<uint32_t> m_firstStop;
  std::vector<uint32_t> m_linkBegin;
  std::vector<StopLink> m_links;
  // By the same i; kForbiddenTransfer when forbidden.
  std::vector<uint32_t> m_sameStopSec;
  uint32_t m_longestWalkSec = 0;
};
}  // namespace timetable

#pragma once

#include "timetable/departures.hpp"
#include "timetable/journey.hpp"
#include "timetable/local_time.hpp"
#include "timetable/stop_links.hpp"
#include "timetable/timetable.hpp"

#include "base/cancellable.hpp"
#include "base/macros.hpp"

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace timetable
{
inline constexpr uint32_t kMaxRides = 4;

struct JourneySource
{
  std::string m_networkId;
  Timetable const * m_timetable;
  RealtimeLookup const * m_realtime = nullptr;
};

struct ServiceDay;

// Keeps the trips of each service day between two Run, so the answers of the RealtimeLookup must not change.
class JourneySearch
{
public:
  // |links| is built on the timetables of |sources|, in the same order. It must outlive the object, like the
  // timetables, the lookups and |cancellable|.
  JourneySearch(std::vector<JourneySource> sources, StopLinks const & links, UtcOffsetFn offset,
                base::Cancellable const & cancellable);
  ~JourneySearch();

  // The non-dominated journeys that leave in [fromUtc, toUtc) and arrive at |arriveByUtc| at the latest, sorted by
  // departure. One dominates another when it leaves no earlier, arrives no later, and has no more rides and no more
  // WalkMinutes(). Trips of the service days from the eve of |fromUtc| to the last one that starts within 12 hours
  // after |toUtc| are used: a journey that needs a later one is not found. Empty when cancelled.
  std::vector<Journey> Run(std::vector<StopWalk> const & access, std::vector<StopWalk> const & egress, int64_t fromUtc,
                           int64_t toUtc, std::optional<int64_t> arriveByUtc = {},
                           WalkOverrides const & overrides = {});

  // Whether a trip of |network| arrives at |utc| or later, with a service day from the eve of |utc| on. Goes through
  // all of these days when there is none: only for a network about to end.
  bool RunsAfter(uint32_t network, int64_t utc);

private:
  DISALLOW_COPY_AND_MOVE(JourneySearch);

  // nullptr when cancelled.
  ServiceDay const * GetServiceDay(uint32_t network, int32_t day, int64_t startUtc);

  std::vector<JourneySource> const m_sources;
  StopLinks const & m_links;
  UtcOffsetFn const m_offset;
  base::Cancellable const & m_cancellable;
  // By network, then by day since 1970-01-01.
  std::map<std::pair<uint32_t, int32_t>, std::unique_ptr<ServiceDay const>> m_serviceDays;
};
}  // namespace timetable

#pragma once

#include "timetable/timetable.hpp"

#include <functional>
#include <map>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace timetable
{
struct StopTime
{
  StopIdx m_stop;
  uint32_t m_arrivalSec, m_departureSec;
  bool m_noPickup;
  bool m_noDropOff = false;
  bool m_phonePickup = false;
  bool m_phoneDropOff = false;
  bool m_approximate = false;
};

class TimetableBuilder
{
public:
  void SetAgency(std::string name, std::string timezone);
  StopIdx AddStop(Stop stop);
  RouteIdx AddRoute(Route route);
  ServiceIdx AddService(std::string const & id);
  void AddServiceDate(ServiceIdx service, Date date);
  void RemoveServiceDate(ServiceIdx service, Date date);
  // |stopTimes| is in visiting order and holds at least two stops. The result stays valid in the built timetable.
  PatternIdx AddTrip(std::string id, std::string headsign, RouteIdx route, ServiceIdx service,
                     std::vector<StopTime> const & stopTimes);
  // Valid until the next AddTrip().
  std::span<PatternStop const> PatternStops(PatternIdx pattern) const { return m_tt.Pattern(pattern); }
  // The last time given for a pair of stops wins.
  void AddTransfer(StopIdx from, StopIdx to, uint32_t minSec);
  // |stopPoints|: index in |points| of each stop of the pattern, not decreasing. The first shape of a pattern stays.
  // false if the shape is not stored: it breaks this rule, leaves the world, or comes second.
  bool SetPatternShape(PatternIdx pattern, std::vector<ms::LatLon> const & points,
                       std::vector<uint32_t> const & stopPoints);
  void ClearPatternShapes();
  // Sorts and indexes, and sets ValidFrom/ValidTo to the first and last days that run at least 10 % of the median
  // number of trips of the days with service. Service calendars are clipped to that period.
  Timetable Build();

private:
  Timetable m_tt;
  std::map<std::vector<PatternStop>, PatternIdx> m_patternIdx;
  std::map<std::vector<ProfileStep>, ProfileIdx> m_profileIdx;
  std::map<std::string, uint32_t, std::less<>> m_headsignIdx;
  std::map<std::pair<StopIdx, StopIdx>, uint32_t> m_transfers;
  std::map<std::vector<Timetable::ShapePoint>, uint32_t> m_shapeIdx;
  // Parallel to m_tt.m_trips, in the order of AddTrip.
  std::vector<std::string> m_tripIds;
  struct ServiceDays
  {
    // Days since 1970-01-01 of m_active[0].
    int32_t m_first = 0;
    std::vector<bool> m_active;
  };
  std::vector<ServiceDays> m_services;
};
}  // namespace timetable

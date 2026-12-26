#include "timetable/timetable_builder.hpp"

#include "base/assert.hpp"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <limits>
#include <numeric>
#include <tuple>

namespace timetable
{
namespace
{
uint64_t constexpr kRegularDayPercent = 10;
}  // namespace

void TimetableBuilder::SetAgency(std::string name, std::string timezone)
{
  m_tt.m_agencyName = std::move(name);
  m_tt.m_timezone = std::move(timezone);
}

StopIdx TimetableBuilder::AddStop(Stop stop)
{
  m_tt.AddStop(stop);
  return static_cast<StopIdx>(m_tt.StopCount() - 1);
}

RouteIdx TimetableBuilder::AddRoute(Route route)
{
  m_tt.m_routes.push_back(std::move(route));
  return static_cast<RouteIdx>(m_tt.m_routes.size() - 1);
}

ServiceIdx TimetableBuilder::AddService(std::string const &)
{
  m_services.emplace_back();
  return static_cast<ServiceIdx>(m_services.size() - 1);
}

void TimetableBuilder::AddServiceDate(ServiceIdx service, Date date)
{
  auto & s = m_services[service];
  int32_t const day = date.ToDays();
  if (s.m_active.empty())
  {
    s.m_first = day;
  }
  else if (day < s.m_first)
  {
    s.m_active.insert(s.m_active.begin(), s.m_first - day, false);
    s.m_first = day;
  }
  size_t const offset = day - s.m_first;
  if (offset >= s.m_active.size())
    s.m_active.resize(offset + 1, false);
  s.m_active[offset] = true;
}

void TimetableBuilder::RemoveServiceDate(ServiceIdx service, Date date)
{
  auto & s = m_services[service];
  int32_t const offset = date.ToDays() - s.m_first;
  if (offset >= 0 && offset < static_cast<int32_t>(s.m_active.size()))
    s.m_active[offset] = false;
}

PatternIdx TimetableBuilder::AddTrip(std::string id, std::string headsign, RouteIdx route, ServiceIdx service,
                                     std::vector<StopTime> const & stopTimes)
{
  CHECK_GREATER_OR_EQUAL(stopTimes.size(), 2, (id));

  std::vector<PatternStop> pattern;
  std::vector<ProfileStep> profile;
  pattern.reserve(stopTimes.size());
  profile.reserve(stopTimes.size());
  uint32_t prevDeparture = stopTimes[0].m_arrivalSec;
  for (auto const & st : stopTimes)
  {
    pattern.push_back({st.m_stop, st.m_noPickup, st.m_noDropOff, st.m_phonePickup, st.m_phoneDropOff});
    profile.push_back({st.m_arrivalSec - prevDeparture, st.m_departureSec - st.m_arrivalSec, st.m_approximate});
    prevDeparture = st.m_departureSec;
  }

  auto const patternIdx = m_patternIdx.try_emplace(pattern, static_cast<PatternIdx>(m_tt.PatternCount()));
  if (patternIdx.second)
  {
    m_tt.m_patternStops.insert(m_tt.m_patternStops.end(), pattern.begin(), pattern.end());
    m_tt.m_patternBegin.push_back(static_cast<uint32_t>(m_tt.m_patternStops.size()));
    m_tt.m_patternShape.push_back(kInvalidIdx);
    m_tt.m_stopShapePoint.resize(m_tt.m_patternStops.size(), 0);
  }
  auto const profileIdx = m_profileIdx.try_emplace(profile, static_cast<ProfileIdx>(m_tt.ProfileCount()));
  if (profileIdx.second)
  {
    m_tt.m_profileSteps.insert(m_tt.m_profileSteps.end(), profile.begin(), profile.end());
    m_tt.m_profileBegin.push_back(static_cast<uint32_t>(m_tt.m_profileSteps.size()));
  }
  auto const headsignIdx = m_headsignIdx.try_emplace(headsign, static_cast<uint32_t>(m_tt.m_headsigns.size()));
  if (headsignIdx.second)
    m_tt.m_headsigns.push_back(std::move(headsign));

  m_tt.m_trips.push_back({patternIdx.first->second, profileIdx.first->second, stopTimes[0].m_arrivalSec, service, route,
                          headsignIdx.first->second});
  m_tripIds.push_back(std::move(id));
  return patternIdx.first->second;
}

void TimetableBuilder::AddTransfer(StopIdx from, StopIdx to, uint32_t minSec)
{
  m_transfers[{from, to}] = minSec;
}

bool TimetableBuilder::SetPatternShape(PatternIdx pattern, std::vector<ms::LatLon> const & points,
                                       std::vector<uint32_t> const & stopPoints)
{
  if (m_tt.m_patternShape[pattern] != kInvalidIdx)
    return false;
  if (stopPoints.size() != m_tt.Pattern(pattern).size() || !std::ranges::is_sorted(stopPoints) ||
      stopPoints.back() >= points.size())
  {
    return false;
  }

  std::vector<Timetable::ShapePoint> shape;
  shape.reserve(points.size());
  for (auto const & p : points)
  {
    // Checked as integers: the build has -ffast-math, where a comparison with NaN may go either way.
    int64_t const lat = std::llround(p.m_lat * Timetable::kShapeUnitsPerDegree);
    int64_t const lon = std::llround(p.m_lon * Timetable::kShapeUnitsPerDegree);
    if (!Timetable::IsInWorld(lat, lon))
      return false;
    shape.push_back({static_cast<int32_t>(lat), static_cast<int32_t>(lon)});
  }

  auto const shapeCount = static_cast<uint32_t>(m_tt.m_shapeBegin.size() - 1);
  auto const [it, added] = m_shapeIdx.try_emplace(std::move(shape), shapeCount);
  if (added)
  {
    m_tt.m_shapePoints.insert(m_tt.m_shapePoints.end(), it->first.begin(), it->first.end());
    m_tt.m_shapeBegin.push_back(static_cast<uint32_t>(m_tt.m_shapePoints.size()));
  }
  m_tt.m_patternShape[pattern] = it->second;
  std::ranges::copy(stopPoints, m_tt.m_stopShapePoint.begin() + m_tt.m_patternBegin[pattern]);
  return true;
}

void TimetableBuilder::ClearPatternShapes()
{
  m_shapeIdx.clear();
  m_tt.m_shapePoints.clear();
  m_tt.m_shapeBegin = {0};
  std::ranges::fill(m_tt.m_patternShape, kInvalidIdx);
  std::ranges::fill(m_tt.m_stopShapePoint, 0);
}

Timetable TimetableBuilder::Build()
{
  Timetable tt = std::move(m_tt);

  std::vector<uint32_t> order(tt.m_trips.size());
  std::iota(order.begin(), order.end(), 0);
  std::stable_sort(order.begin(), order.end(), [&tt](uint32_t a, uint32_t b)
  {
    Trip const & ta = tt.m_trips[a];
    Trip const & tb = tt.m_trips[b];
    return std::tie(ta.m_pattern, ta.m_startSec) < std::tie(tb.m_pattern, tb.m_startSec);
  });
  std::vector<Trip> sorted;
  sorted.reserve(order.size());
  for (uint32_t const i : order)
  {
    sorted.push_back(tt.m_trips[i]);
    tt.m_tripIds.Add(m_tripIds[i]);
  }
  tt.m_trips = std::move(sorted);

  std::vector<uint64_t> tripCount(m_services.size(), 0);
  for (auto const & trip : tt.m_trips)
    ++tripCount[trip.m_service];

  int32_t lo = std::numeric_limits<int32_t>::max(), hi = std::numeric_limits<int32_t>::min();
  for (ServiceIdx s = 0; s < m_services.size(); ++s)
  {
    if (tripCount[s] == 0 || m_services[s].m_active.empty())
      continue;
    lo = std::min(lo, m_services[s].m_first);
    hi = std::max(hi, m_services[s].m_first + static_cast<int32_t>(m_services[s].m_active.size()) - 1);
  }

  std::vector<uint64_t> tripsPerDay(lo <= hi ? hi - lo + 1 : 0, 0);
  for (ServiceIdx s = 0; s < m_services.size(); ++s)
  {
    if (tripCount[s] == 0)
      continue;
    auto const & days = m_services[s];
    for (size_t i = 0; i < days.m_active.size(); ++i)
      if (days.m_active[i])
        tripsPerDay[days.m_first + static_cast<int32_t>(i) - lo] += tripCount[s];
  }

  std::vector<uint64_t> activeDays;
  std::copy_if(tripsPerDay.begin(), tripsPerDay.end(), std::back_inserter(activeDays),
               [](uint64_t n) { return n > 0; });

  int32_t first = 0, last = -1;
  if (!activeDays.empty())
  {
    auto const mid = activeDays.begin() + activeDays.size() / 2;
    std::nth_element(activeDays.begin(), mid, activeDays.end());
    // A service that outlives the others by a few trips a day would otherwise stretch the validity, and queries
    // past the regular service would report NoService instead of Expired.
    auto const isRegular = [median = *mid](uint64_t n) { return n * 100 >= median * kRegularDayPercent; };
    first = lo +
            static_cast<int32_t>(std::find_if(tripsPerDay.begin(), tripsPerDay.end(), isRegular) - tripsPerDay.begin());
    last = hi - static_cast<int32_t>(std::find_if(tripsPerDay.rbegin(), tripsPerDay.rend(), isRegular) -
                                     tripsPerDay.rbegin());
    tt.m_validFrom = Date::FromDays(first);
    tt.m_validTo = Date::FromDays(last);
  }

  Timetable::CalendarIndex calendars;
  for (auto const & days : m_services)
  {
    std::vector<uint64_t> words(tt.CalendarWords(), 0);
    for (size_t i = 0; i < days.m_active.size(); ++i)
    {
      int32_t const day = days.m_first + static_cast<int32_t>(i);
      if (days.m_active[i] && day >= first && day <= last)
        words[(day - first) / 64] |= uint64_t{1} << ((day - first) % 64);
    }
    tt.AddServiceCalendar(std::move(words), calendars);
  }

  tt.m_transfers.reserve(m_transfers.size());
  for (auto const & [stops, minSec] : m_transfers)
    tt.m_transfers.push_back({stops.first, stops.second, minSec});

  tt.Finish();
  return tt;
}
}  // namespace timetable

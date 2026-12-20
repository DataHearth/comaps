#include "timetable/timetable_builder.hpp"

#include "base/assert.hpp"

#include <algorithm>
#include <iterator>
#include <limits>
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
  m_tt.m_stops.push_back(std::move(stop));
  return static_cast<StopIdx>(m_tt.m_stops.size() - 1);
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

void TimetableBuilder::AddTrip(std::string id, std::string headsign, RouteIdx route, ServiceIdx service,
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
    pattern.push_back({st.m_stop, st.m_noPickup});
    profile.push_back({st.m_arrivalSec - prevDeparture, st.m_departureSec - st.m_arrivalSec});
    prevDeparture = st.m_departureSec;
  }

  auto const patternIdx = m_patternIdx.try_emplace(pattern, static_cast<PatternIdx>(m_tt.m_patterns.size()));
  if (patternIdx.second)
    m_tt.m_patterns.push_back(std::move(pattern));
  auto const profileIdx = m_profileIdx.try_emplace(profile, static_cast<ProfileIdx>(m_tt.m_profiles.size()));
  if (profileIdx.second)
    m_tt.m_profiles.push_back(std::move(profile));

  m_tt.m_trips.push_back({std::move(id), std::move(headsign), patternIdx.first->second, profileIdx.first->second,
                          stopTimes[0].m_arrivalSec, service, route});
}

Timetable TimetableBuilder::Build()
{
  Timetable tt = std::move(m_tt);

  std::stable_sort(tt.m_trips.begin(), tt.m_trips.end(), [](Trip const & a, Trip const & b)
  { return std::tie(a.m_pattern, a.m_startSec) < std::tie(b.m_pattern, b.m_startSec); });

  tt.BuildIndexes();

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

  tt.m_calendars.assign(m_services.size(), {});
  if (!activeDays.empty())
  {
    auto const mid = activeDays.begin() + activeDays.size() / 2;
    std::nth_element(activeDays.begin(), mid, activeDays.end());
    // A service that outlives the others by a few trips a day would otherwise stretch the validity, and queries
    // past the regular service would report NoService instead of Expired.
    auto const isRegular = [median = *mid](uint64_t n) { return n * 100 >= median * kRegularDayPercent; };
    int32_t const first = lo + static_cast<int32_t>(std::find_if(tripsPerDay.begin(), tripsPerDay.end(), isRegular) -
                                                    tripsPerDay.begin());
    int32_t const last = hi - static_cast<int32_t>(std::find_if(tripsPerDay.rbegin(), tripsPerDay.rend(), isRegular) -
                                                   tripsPerDay.rbegin());

    tt.m_validFrom = Date::FromDays(first);
    tt.m_validTo = Date::FromDays(last);
    for (ServiceIdx s = 0; s < m_services.size(); ++s)
    {
      auto & bits = tt.m_calendars[s];
      bits.assign(last - first + 1, false);
      auto const & days = m_services[s];
      for (size_t i = 0; i < days.m_active.size(); ++i)
      {
        int32_t const day = days.m_first + static_cast<int32_t>(i);
        if (days.m_active[i] && day >= first && day <= last)
          bits[day - first] = true;
      }
    }
  }
  return tt;
}
}  // namespace timetable

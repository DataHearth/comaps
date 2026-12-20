#include "timetable/timetable_builder.hpp"

#include "base/assert.hpp"

#include <algorithm>
#include <numeric>
#include <tuple>

namespace timetable
{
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

  tt.m_tripBegin.assign(tt.m_patterns.size() + 1, 0);
  for (auto const & trip : tt.m_trips)
    ++tt.m_tripBegin[trip.m_pattern + 1];
  std::partial_sum(tt.m_tripBegin.begin(), tt.m_tripBegin.end(), tt.m_tripBegin.begin());

  tt.m_visitBegin.assign(tt.m_stops.size() + 1, 0);
  for (auto const & pattern : tt.m_patterns)
    for (auto const & ps : pattern)
      ++tt.m_visitBegin[ps.m_stop + 1];
  std::partial_sum(tt.m_visitBegin.begin(), tt.m_visitBegin.end(), tt.m_visitBegin.begin());
  tt.m_visits.resize(tt.m_visitBegin.back());
  auto next = tt.m_visitBegin;
  for (PatternIdx p = 0; p < tt.m_patterns.size(); ++p)
    for (uint32_t pos = 0; pos < tt.m_patterns[p].size(); ++pos)
      tt.m_visits[next[tt.m_patterns[p][pos].m_stop]++] = {p, pos};

  std::vector<bool> used(m_services.size(), false);
  for (auto const & trip : tt.m_trips)
    used[trip.m_service] = true;

  bool any = false;
  int32_t first = 0, last = 0;
  for (ServiceIdx s = 0; s < m_services.size(); ++s)
  {
    if (!used[s])
      continue;
    auto const & days = m_services[s].m_active;
    auto const firstActive = std::find(days.begin(), days.end(), true);
    if (firstActive == days.end())
      continue;
    auto const lastActive = std::find(days.rbegin(), days.rend(), true);
    int32_t const lo = m_services[s].m_first + static_cast<int32_t>(firstActive - days.begin());
    int32_t const hi = m_services[s].m_first + static_cast<int32_t>(days.rend() - lastActive) - 1;
    first = any ? std::min(first, lo) : lo;
    last = any ? std::max(last, hi) : hi;
    any = true;
  }

  tt.m_calendars.assign(m_services.size(), {});
  if (any)
  {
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

#include "timetable/timetable.hpp"

#include <numeric>

namespace timetable
{
void Timetable::BuildIndexes()
{
  m_tripBegin.assign(m_patterns.size() + 1, 0);
  for (auto const & trip : m_trips)
    ++m_tripBegin[trip.m_pattern + 1];
  std::partial_sum(m_tripBegin.begin(), m_tripBegin.end(), m_tripBegin.begin());

  m_visitBegin.assign(m_stops.size() + 1, 0);
  for (auto const & pattern : m_patterns)
    for (auto const & ps : pattern)
      ++m_visitBegin[ps.m_stop + 1];
  std::partial_sum(m_visitBegin.begin(), m_visitBegin.end(), m_visitBegin.begin());
  m_visits.resize(m_visitBegin.back());
  auto next = m_visitBegin;
  for (PatternIdx p = 0; p < m_patterns.size(); ++p)
    for (uint32_t pos = 0; pos < m_patterns[p].size(); ++pos)
      m_visits[next[m_patterns[p][pos].m_stop]++] = {p, pos};

  std::vector<Modes> patternModes(m_patterns.size(), 0);
  for (auto const & trip : m_trips)
    patternModes[trip.m_pattern] |= ModeBit(ModeOfRouteType(m_routes[trip.m_route].m_type));
  m_stopModes.assign(m_stops.size(), 0);
  for (PatternIdx p = 0; p < m_patterns.size(); ++p)
    for (auto const & ps : m_patterns[p])
      m_stopModes[ps.m_stop] |= patternModes[p];
}

std::span<Trip const> Timetable::TripsOf(PatternIdx pattern) const
{
  return std::span(m_trips).subspan(m_tripBegin[pattern], m_tripBegin[pattern + 1] - m_tripBegin[pattern]);
}

std::span<StopVisit const> Timetable::VisitsOf(StopIdx stop) const
{
  return std::span(m_visits).subspan(m_visitBegin[stop], m_visitBegin[stop + 1] - m_visitBegin[stop]);
}

bool Timetable::IsActive(ServiceIdx service, Date date) const
{
  if (date < m_validFrom || m_validTo < date)
    return false;
  return m_calendars[service][date.ToDays() - m_validFrom.ToDays()];
}

uint32_t Timetable::DepartureSec(Trip const & trip, uint32_t pos) const
{
  auto const & profile = m_profiles[trip.m_profile];
  uint32_t sec = trip.m_startSec;
  for (uint32_t i = 0; i <= pos; ++i)
    sec += profile[i].m_travelSec + profile[i].m_dwellSec;
  return sec;
}
}  // namespace timetable

#include "timetable/timetable.hpp"

namespace timetable
{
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

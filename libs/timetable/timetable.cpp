#include "timetable/timetable.hpp"

#include "base/assert.hpp"

#include <numeric>
#include <utility>

namespace timetable
{
uint32_t Timetable::CalendarDays() const
{
  if (m_validFrom == Date{} && m_validTo == Date{})
    return 0;
  return static_cast<uint32_t>(m_validTo.ToDays() - m_validFrom.ToDays() + 1);
}

void Timetable::AddServiceCalendar(std::vector<uint64_t> words, CalendarIndex & index)
{
  ASSERT_EQUAL(words.size(), CalendarWords(), ());
  auto const calendar = static_cast<uint32_t>(index.size());
  auto const [it, added] = index.try_emplace(std::move(words), calendar);
  if (added)
    m_calendarBits.insert(m_calendarBits.end(), it->first.begin(), it->first.end());
  m_serviceCalendar.push_back(it->second);
}

void Timetable::AddStop(Stop const & stop)
{
  m_stopIds.Add(stop.m_id);
  m_stopNames.Add(stop.m_name);
  m_stopPos.push_back(stop.m_pos);
  m_stopParent.push_back(stop.m_parent);
}

void Timetable::Finish()
{
  m_stopIds.ShrinkToFit();
  m_stopNames.ShrinkToFit();
  m_stopPos.shrink_to_fit();
  m_stopParent.shrink_to_fit();
  m_routes.shrink_to_fit();
  m_patternStops.shrink_to_fit();
  m_patternBegin.shrink_to_fit();
  m_profileSteps.shrink_to_fit();
  m_profileBegin.shrink_to_fit();
  m_trips.shrink_to_fit();
  m_tripIds.ShrinkToFit();
  m_headsigns.shrink_to_fit();
  m_serviceCalendar.shrink_to_fit();
  m_calendarBits.shrink_to_fit();
  m_transfers.shrink_to_fit();
  m_shapePoints.shrink_to_fit();
  m_shapeBegin.shrink_to_fit();
  m_patternShape.shrink_to_fit();
  m_stopShapePoint.shrink_to_fit();

  m_tripBegin.assign(PatternCount() + 1, 0);
  for (auto const & trip : m_trips)
    ++m_tripBegin[trip.m_pattern + 1];
  std::partial_sum(m_tripBegin.begin(), m_tripBegin.end(), m_tripBegin.begin());

  m_visitBegin.assign(StopCount() + 1, 0);
  for (auto const & ps : m_patternStops)
    ++m_visitBegin[ps.m_stop + 1];
  std::partial_sum(m_visitBegin.begin(), m_visitBegin.end(), m_visitBegin.begin());
  m_visits.resize(m_visitBegin.back());
  auto next = m_visitBegin;
  for (PatternIdx p = 0; p < PatternCount(); ++p)
  {
    auto const pattern = Pattern(p);
    for (uint32_t pos = 0; pos < pattern.size(); ++pos)
      m_visits[next[pattern[pos].m_stop]++] = {p, pos};
  }

  std::vector<Modes> patternModes(PatternCount(), 0);
  for (auto const & trip : m_trips)
    patternModes[trip.m_pattern] |= ModeBit(ModeOfRouteType(m_routes[trip.m_route].m_type));
  m_stopModes.assign(StopCount(), 0);
  for (PatternIdx p = 0; p < PatternCount(); ++p)
    for (auto const & ps : Pattern(p))
      m_stopModes[ps.m_stop] |= patternModes[p];
}

std::span<PatternStop const> Timetable::Pattern(PatternIdx idx) const
{
  return std::span(m_patternStops).subspan(m_patternBegin[idx], m_patternBegin[idx + 1] - m_patternBegin[idx]);
}

std::span<ProfileStep const> Timetable::Profile(ProfileIdx idx) const
{
  return std::span(m_profileSteps).subspan(m_profileBegin[idx], m_profileBegin[idx + 1] - m_profileBegin[idx]);
}

std::span<Trip const> Timetable::TripsOf(PatternIdx pattern) const
{
  return std::span(m_trips).subspan(m_tripBegin[pattern], m_tripBegin[pattern + 1] - m_tripBegin[pattern]);
}

std::string_view Timetable::TripId(Trip const & trip) const
{
  ASSERT(&trip >= m_trips.data() && &trip < m_trips.data() + m_trips.size(), ());
  return m_tripIds[static_cast<uint32_t>(&trip - m_trips.data())];
}

std::span<StopVisit const> Timetable::VisitsOf(StopIdx stop) const
{
  return std::span(m_visits).subspan(m_visitBegin[stop], m_visitBegin[stop + 1] - m_visitBegin[stop]);
}

bool Timetable::IsActive(ServiceIdx service, Date date) const
{
  if (date < m_validFrom || m_validTo < date)
    return false;
  uint32_t const day = static_cast<uint32_t>(date.ToDays() - m_validFrom.ToDays());
  if (day >= CalendarDays())
    return false;
  uint64_t const word = m_calendarBits[m_serviceCalendar[service] * CalendarWords() + day / 64];
  return (word >> (day % 64)) & 1;
}

uint32_t Timetable::DepartureSec(Trip const & trip, uint32_t pos) const
{
  auto const profile = Profile(trip.m_profile);
  uint32_t sec = trip.m_startSec;
  for (uint32_t i = 0; i <= pos; ++i)
    sec += profile[i].m_travelSec + profile[i].m_dwellSec;
  return sec;
}

bool Timetable::IsInWorld(int64_t lat, int64_t lon)
{
  // No std::abs: it leaves the lowest integer negative, which llround may return for a huge or NaN coordinate.
  return lat >= -90'000'000 && lat <= 90'000'000 && lon >= -180'000'000 && lon <= 180'000'000;
}

std::vector<ms::LatLon> Timetable::ShapeBetween(PatternIdx pattern, uint32_t fromPos, uint32_t toPos) const
{
  ASSERT_LESS_OR_EQUAL(fromPos, toPos, ());
  ASSERT_LESS(toPos, Pattern(pattern).size(), ());
  uint32_t const shape = m_patternShape[pattern];
  if (shape == kInvalidIdx)
    return {};

  uint32_t const firstStop = m_patternBegin[pattern];
  uint32_t const first = m_shapeBegin[shape] + m_stopShapePoint[firstStop + fromPos];
  uint32_t const last = m_shapeBegin[shape] + m_stopShapePoint[firstStop + toPos];
  std::vector<ms::LatLon> points;
  points.reserve(last - first + 1);
  for (uint32_t i = first; i <= last; ++i)
    points.emplace_back(m_shapePoints[i].m_lat / kShapeUnitsPerDegree, m_shapePoints[i].m_lon / kShapeUnitsPerDegree);
  return points;
}
}  // namespace timetable

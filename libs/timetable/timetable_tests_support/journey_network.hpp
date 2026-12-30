#pragma once

#include "timetable/date.hpp"
#include "timetable/journey.hpp"
#include "timetable/timetable.hpp"
#include "timetable/timetable_builder.hpp"

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace timetable
{
namespace tests_support
{
enum JourneyStop : StopIdx
{
  kStopA,
  kStopB,
  kStopC,
  kStopD
};

inline int32_t JourneyOffset(std::string const & /* timezone */, int64_t /* utcSec */)
{
  return 3600;
}

constexpr uint32_t Sec(uint32_t hour, uint32_t minute, uint32_t second = 0)
{
  return hour * 3600 + minute * 60 + second;
}

inline int64_t JourneyUtc(Date date, uint32_t secOfDay)
{
  return int64_t{date.ToDays()} * 86400 + secOfDay - 3600;
}

// Lines 1 and 2, and service 0 from 14 to 18 December 2026, without stops nor trips.
inline TimetableBuilder EmptyJourneyNetwork()
{
  TimetableBuilder b;
  b.SetAgency("Test", "Etc/GMT-1");
  b.AddRoute({"1", "1", "Line 1"});
  b.AddRoute({"2", "2", "Line 2"});
  auto const week = b.AddService("WK");
  for (uint8_t day = 14; day <= 18; ++day)
    b.AddServiceDate(week, Date{2026, 12, day});
  return b;
}

// The stops of JourneyStop. B and C are 80.6 m apart, the others are out of reach of each other on foot.
inline TimetableBuilder FourStops()
{
  auto b = EmptyJourneyNetwork();
  b.AddStop({"A", "A", {43.6000, 1.4400}});
  b.AddStop({"B", "B", {43.6100, 1.4400}});
  b.AddStop({"C", "C", {43.6100, 1.4410}});
  b.AddStop({"D", "D", {43.6200, 1.4410}});
  return b;
}

inline void AddRide(TimetableBuilder & b, std::string id, RouteIdx route, StopIdx from, StopIdx to,
                    uint32_t departureSec, uint32_t arrivalSec)
{
  b.AddTrip(std::move(id), "", route, 0 /* service */,
            {{from, departureSec, departureSec, false}, {to, arrivalSec, arrivalSec, false}});
}

// A to B at 08:00.
inline void AddLine1(TimetableBuilder & b)
{
  AddRide(b, "1", 0, kStopA, kStopB, Sec(8, 0), Sec(8, 10));
}

// C to D at 08:12 and 08:13.
inline void AddLine2(TimetableBuilder & b)
{
  AddRide(b, "2-0812", 1, kStopC, kStopD, Sec(8, 12), Sec(8, 22));
  AddRide(b, "2-0813", 1, kStopC, kStopD, Sec(8, 13), Sec(8, 23));
}

inline Timetable JourneyNetwork()
{
  auto b = FourStops();
  AddLine1(b);
  AddLine2(b);
  return b.Build();
}

// All the times and marks of |journey|, to compare two of them.
inline std::vector<int64_t> TimesOf(Journey const & journey)
{
  std::vector<int64_t> times{journey.m_departureUtc, journey.m_arrivalUtc};
  for (JourneyRide const & r : journey.m_rides)
  {
    times.insert(times.end(),
                 {r.m_departureUtc, r.m_arrivalUtc, r.m_scheduledDepartureUtc, r.m_scheduledArrivalUtc,
                  r.m_realtimeDeparture, r.m_realtimeArrival, r.m_approximateDeparture, r.m_approximateArrival});
  }
  return times;
}
}  // namespace tests_support
}  // namespace timetable

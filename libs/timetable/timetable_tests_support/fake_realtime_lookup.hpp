#pragma once

#include "timetable/departures.hpp"
#include "timetable/timetable.hpp"

#include "base/assert.hpp"

#include <cstdint>
#include <map>
#include <string_view>
#include <tuple>

namespace timetable
{
namespace tests_support
{
class FakeRealtimeLookup : public RealtimeLookup
{
public:
  explicit FakeRealtimeLookup(Timetable const & tt) : m_tt(tt) {}

  // |pos| is the position in the pattern of the trip whose GTFS id is |tripId|.
  void Set(Date serviceDate, std::string_view tripId, uint32_t pos, RtPassage passage)
  {
    for (PatternIdx pattern = 0; pattern < m_tt.PatternCount(); ++pattern)
    {
      auto const trips = m_tt.TripsOf(pattern);
      for (uint32_t i = 0; i < trips.size(); ++i)
      {
        if (m_tt.TripId(trips[i]) == tripId)
        {
          m_passages[{serviceDate.ToDays(), pattern, i, pos}] = passage;
          return;
        }
      }
    }
    CHECK(false, ("No trip", tripId));
  }

  RtPassage Find(Date serviceDate, PatternIdx pattern, uint32_t tripInPattern, uint32_t pos) const override
  {
    auto const it = m_passages.find({serviceDate.ToDays(), pattern, tripInPattern, pos});
    return it == m_passages.end() ? RtPassage{} : it->second;
  }

private:
  Timetable const & m_tt;
  std::map<std::tuple<int32_t, PatternIdx, uint32_t, uint32_t>, RtPassage> m_passages;
};
}  // namespace tests_support
}  // namespace timetable

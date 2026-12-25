#include "timetable/stop_links.hpp"

#include "geometry/distance_on_sphere.hpp"
#include "geometry/point3d.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace timetable
{
namespace
{
double constexpr kWalkMetersPerSec = 5000.0 / 3600;
// Streets are longer than the straight line.
double constexpr kDetour = 1.3;
double constexpr kMaxDistanceM = kMaxLinkWalkSec * kWalkMetersPerSec / kDetour;

uint32_t EstimateWalkSec(double distanceM)
{
  return std::min(static_cast<uint32_t>(std::ceil(distanceM * kDetour / kWalkMetersPerSec)), kMaxLinkWalkSec);
}

// The Earth is cut into cubes as wide as the longest link: a stop has its links in its cube and the 26 around it, as
// a chord is shorter than its arc. Unlike a grid of degrees, this holds near the poles and the 180th meridian.
struct GridStop
{
  // Of the cube; the last coordinate is in the low bits, so that a column of cubes is one range of keys.
  uint64_t m_key;
  StopRef m_stop;
};

uint64_t CubeKey(int64_t x, int64_t y, int64_t z)
{
  int64_t constexpr kBias = 1 << 20;
  return (static_cast<uint64_t>(x + kBias) << 42) | (static_cast<uint64_t>(y + kBias) << 21) |
         static_cast<uint64_t>(z + kBias);
}

int64_t CubeCoord(double meters)
{
  return static_cast<int64_t>(std::floor(meters / kMaxDistanceM));
}
}  // namespace

StopLinks::StopLinks(std::vector<Timetable const *> const & timetables)
{
  uint32_t stopCount = 0;
  std::vector<GridStop> grid;
  for (uint32_t network = 0; network < timetables.size(); ++network)
  {
    Timetable const & tt = *timetables[network];
    m_firstStop.push_back(stopCount);
    stopCount += static_cast<uint32_t>(tt.StopCount());
    for (StopIdx stop = 0; stop < tt.StopCount(); ++stop)
    {
      if (tt.VisitsOf(stop).empty())
        continue;
      auto const v = ms::ToVector(tt.StopPos(stop));
      grid.push_back({CubeKey(CubeCoord(v.x), CubeCoord(v.y), CubeCoord(v.z)), {network, stop}});
    }
  }
  std::ranges::sort(grid, {}, [](GridStop const & s) { return std::pair(s.m_key, s.m_stop); });

  m_linkBegin.reserve(stopCount + 1);
  m_linkBegin.push_back(0);
  for (uint32_t network = 0; network < timetables.size(); ++network)
  {
    Timetable const & tt = *timetables[network];
    for (StopIdx stop = 0; stop < tt.StopCount(); ++stop)
    {
      if (!tt.VisitsOf(stop).empty())
      {
        ms::LatLon const & from = tt.StopPos(stop);
        auto const v = ms::ToVector(from);
        int64_t const z = CubeCoord(v.z);
        for (int64_t x = CubeCoord(v.x) - 1; x <= CubeCoord(v.x) + 1; ++x)
        {
          for (int64_t y = CubeCoord(v.y) - 1; y <= CubeCoord(v.y) + 1; ++y)
          {
            for (auto it = std::ranges::lower_bound(grid, CubeKey(x, y, z - 1), {}, &GridStop::m_key);
                 it != grid.end() && it->m_key <= CubeKey(x, y, z + 1); ++it)
            {
              StopRef const to = it->m_stop;
              if (to == StopRef{network, stop})
                continue;
              double const distanceM = ms::DistanceOnEarth(from, timetables[to.m_network]->StopPos(to.m_stop));
              if (distanceM > kMaxDistanceM)
                continue;
              uint32_t const walkSec = EstimateWalkSec(distanceM);
              m_links.push_back({to, walkSec, walkSec + kBoardingMarginSec});
            }
          }
        }
        std::ranges::sort(m_links.begin() + m_linkBegin.back(), m_links.end(), {}, &StopLink::m_to);
      }
      m_linkBegin.push_back(static_cast<uint32_t>(m_links.size()));
    }
  }
  m_links.shrink_to_fit();
}

std::span<StopLink const> StopLinks::From(StopRef stop) const
{
  uint32_t const i = m_firstStop[stop.m_network] + stop.m_stop;
  return std::span(m_links).subspan(m_linkBegin[i], m_linkBegin[i + 1] - m_linkBegin[i]);
}

uint32_t StopLinks::SameStopSec(StopRef) const
{
  return kBoardingMarginSec;
}
}  // namespace timetable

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
// Streets are longer than the straight line.
double constexpr kDetour = 1.3;
double constexpr kMaxDistanceM = kMaxLinkWalkSec * kWalkMetersPerSec / kDetour;
// The importers keep nothing longer, but a damaged file may hold a time that overflows once added to another.
uint32_t constexpr kMaxPublishedSec = 24 * 3600;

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

uint32_t EstimateWalkSec(double distanceM)
{
  return static_cast<uint32_t>(std::ceil(distanceM * kDetour / kWalkMetersPerSec));
}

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
  m_sameStopSec.assign(stopCount, kBoardingMarginSec);
  for (uint32_t network = 0; network < timetables.size(); ++network)
  {
    Timetable const & tt = *timetables[network];
    for (StopIdx stop = 0; stop < tt.StopCount(); ++stop)
    {
      if (!tt.VisitsOf(stop).empty())
      {
        auto const published = std::ranges::equal_range(tt.Transfers(), stop, {}, &PublishedTransfer::m_from);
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
              if (to == StopRef{network, stop} ||
                  (to.m_network == network &&
                   std::ranges::binary_search(published, to.m_stop, {}, &PublishedTransfer::m_to)))
              {
                continue;
              }
              double const distanceM = ms::DistanceOnEarth(from, timetables[to.m_network]->StopPos(to.m_stop));
              if (distanceM > kMaxDistanceM)
                continue;
              uint32_t const walkSec = std::min(EstimateWalkSec(distanceM), kMaxLinkWalkSec);
              m_links.push_back({to, walkSec, walkSec + kBoardingMarginSec});
            }
          }
        }
        for (PublishedTransfer const & transfer : published)
        {
          bool const isForbidden = transfer.m_minSec == kForbiddenTransfer;
          uint32_t const minSec = std::min(transfer.m_minSec, kMaxPublishedSec);
          if (transfer.m_to == stop)
          {
            m_sameStopSec[IndexOf({network, stop})] = isForbidden ? kForbiddenTransfer : minSec;
          }
          else if (!isForbidden && !tt.VisitsOf(transfer.m_to).empty())
          {
            uint32_t const walkSec = EstimateWalkSec(ms::DistanceOnEarth(from, tt.StopPos(transfer.m_to)));
            m_links.push_back({{network, transfer.m_to}, std::min(walkSec, minSec), minSec, true /* m_isPublished */});
          }
        }
        std::ranges::sort(m_links.begin() + m_linkBegin.back(), m_links.end(), {}, &StopLink::m_to);
      }
      m_linkBegin.push_back(static_cast<uint32_t>(m_links.size()));
    }
  }
  m_links.shrink_to_fit();
  for (StopLink const & link : m_links)
    m_longestWalkSec = std::max(m_longestWalkSec, link.m_walkSec);
}

std::span<StopLink const> StopLinks::From(StopRef stop) const
{
  uint32_t const i = IndexOf(stop);
  return std::span(m_links).subspan(m_linkBegin[i], m_linkBegin[i + 1] - m_linkBegin[i]);
}

StopLink const * StopLinks::Between(StopRef from, StopRef to) const
{
  auto const links = From(from);
  auto const it = std::ranges::lower_bound(links, to, {}, &StopLink::m_to);
  return it != links.end() && it->m_to == to ? &*it : nullptr;
}

std::optional<uint32_t> StopLinks::SameStopSec(StopRef stop) const
{
  uint32_t const sec = m_sameStopSec[IndexOf(stop)];
  return sec == kForbiddenTransfer ? std::nullopt : std::optional(sec);
}
}  // namespace timetable

#include "timetable/shape_simplifier.hpp"

#include "geometry/mercator.hpp"
#include "geometry/parametrized_segment.hpp"
#include "geometry/point2d.hpp"
#include "geometry/simplification.hpp"

#include "base/math.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace timetable
{
namespace
{
double constexpr kMaxStopDistanceM = 500.0;
double constexpr kSameDistanceM = 1.0;
// How far a shape may go on past the terminus, measured along it.
double constexpr kMaxPastStopM = 30.0;
double constexpr kCostUnitsPerMeter = 10.0;
// Places of the stops of one pattern, all together. Real ones stay under 10,000: a contrived shape, which keeps turning
// near all its stops, would exhaust the memory.
size_t constexpr kMaxPlaces = 4'000'000;
// SimplifyDP may call itself once per point: a contrived file would exhaust the stack.
size_t constexpr kMaxPointsAtOnce = 500;

double MetersInMercator(double lat)
{
  return mercator::Bounds::kMetersInDegree * std::cos(math::DegToRad(lat));
}

// A place on the shape where a stop may be.
struct StopPlace
{
  uint32_t m_segment;
  // Index among the candidates of the previous stop.
  uint32_t m_previous;
  m2::PointD m_point;
  // Sum of the distances from the stops to the shape, up to this one, in decimetres. Whole, so that where the shape
  // passes twice at the same place both are worth the same, and the first is taken.
  uint64_t m_cost;
};

// One candidate per stop, in the order of the shape, with the smallest sum of distances. Empty if there is none, or if
// there are too many candidates.
// Going from one stop to the next instead, each to its nearest point, fails where the shape comes back on its steps.
std::vector<StopPlace> PlaceStops(std::vector<m2::PointD> const & shape, std::span<ms::LatLon const> stops)
{
  std::vector<double> lengths(shape.size(), 0.0);
  for (size_t i = 1; i < shape.size(); ++i)
    lengths[i] = lengths[i - 1] + shape[i - 1].Length(shape[i]);

  // Per stop, sorted by segment, at most one per segment.
  std::vector<std::vector<StopPlace>> candidates(stops.size());
  size_t placeCount = 0;
  for (size_t s = 0; s < stops.size(); ++s)
  {
    m2::PointD const stop = mercator::FromLatLon(stops[s]);
    double const metersInMercator = MetersInMercator(stops[s].m_lat);
    double const radius = kMaxStopDistanceM / metersInMercator;
    auto const cost = [&](double distance)
    { return static_cast<uint64_t>(std::llround(distance * metersInMercator * kCostUnitsPerMeter)); };

    // The best candidate of the previous stop on the segments before the current one.
    StopPlace const * best = nullptr;
    size_t next = 0;
    for (size_t segment = 0; segment + 1 < shape.size();)
    {
      m2::ParametrizedSegment<m2::PointD> const line(shape[segment], shape[segment + 1]);
      m2::PointD const nearest = line.ClosestPointTo(stop);
      double const distance = nearest.Length(stop);
      if (distance <= radius)
      {
        if (s == 0)
        {
          candidates[s].push_back({static_cast<uint32_t>(segment), 0, nearest, cost(distance)});
        }
        else
        {
          auto const & before = candidates[s - 1];
          for (; next < before.size() && before[next].m_segment < segment; ++next)
            if (!best || before[next].m_cost < best->m_cost)
              best = &before[next];

          std::optional<StopPlace> found;
          auto const place = [&](StopPlace const & previous, m2::PointD const & point)
          {
            double const toPoint = point.Length(stop);
            uint64_t const total = previous.m_cost + cost(toPoint);
            if (toPoint <= radius && (!found || total < found->m_cost))
              found = {static_cast<uint32_t>(segment), static_cast<uint32_t>(&previous - before.data()), point, total};
          };
          if (best)
            place(*best, nearest);
          if (next < before.size() && before[next].m_segment == segment)
          {
            // On the same segment, the stop cannot come before the previous one.
            auto const & start = shape[segment];
            m2::PointD const & reached = before[next].m_point;
            place(before[next], start.SquaredLength(nearest) < start.SquaredLength(reached) ? reached : nearest);
          }
          if (found)
            candidates[s].push_back(*found);
        }
        if (placeCount + candidates[s].size() > kMaxPlaces)
          return {};
      }

      // The shape needs at least that length to come within reach.
      double const within = lengths[segment + 1] + distance - radius;
      auto const reach = std::upper_bound(lengths.begin() + segment + 2, lengths.end(), within);
      segment = reach - lengths.begin() - 1;
    }
    if (candidates[s].empty())
      return {};
    placeCount += candidates[s].size();
  }

  uint32_t index = static_cast<uint32_t>(std::ranges::min_element(candidates.back(), {}, &StopPlace::m_cost) -
                                         candidates.back().begin());
  std::vector<StopPlace> chosen(stops.size());
  for (size_t s = stops.size(); s-- > 0;)
  {
    chosen[s] = candidates[s][index];
    index = chosen[s].m_previous;
  }

  // A published shape goes from the first stop to the last one, sometimes with a loop at the terminus that passes the
  // stop again. Both passes are then as near, give or take the precision of the drawing: the loop is part of the trip.
  auto const preferEnd = [&](StopPlace & place, ms::LatLon const & latLon, bool atStart)
  {
    m2::PointD const stop = mercator::FromLatLon(latLon);
    double const metersInMercator = MetersInMercator(latLon.m_lat);
    double left = kMaxPastStopM / metersInMercator;

    StopPlace nearest = place;
    double nearestDistance = std::numeric_limits<double>::max();
    bool isAtLimit = false;
    for (size_t i = 0; i + 1 < shape.size() && left > 0; ++i)
    {
      size_t const segment = atStart ? i : shape.size() - 2 - i;
      m2::PointD const & begin = shape[atStart ? segment : segment + 1];
      m2::PointD end = shape[atStart ? segment + 1 : segment];
      double const length = begin.Length(end);
      bool const isCut = length > left;
      if (isCut)
        end = begin + (end - begin) * (left / length);
      left -= length;

      m2::PointD const point = m2::ParametrizedSegment<m2::PointD>(begin, end).ClosestPointTo(stop);
      if (double const distance = point.Length(stop); distance < nearestDistance)
      {
        nearestDistance = distance;
        nearest.m_segment = static_cast<uint32_t>(segment);
        nearest.m_point = point;
        // The shape gets nearer still beyond the limit: this is not another pass.
        isAtLimit = isCut && point == end;
      }
    }

    bool const isFurther = atStart ? nearest.m_segment < place.m_segment : nearest.m_segment > place.m_segment;
    if (!isAtLimit && isFurther && (nearestDistance - place.m_point.Length(stop)) * metersInMercator <= kSameDistanceM)
      place = nearest;
  };
  preferEnd(chosen.front(), stops.front(), true /* atStart */);
  preferEnd(chosen.back(), stops.back(), false /* atStart */);
  return chosen;
}
}  // namespace

std::optional<FittedShape> FitShape(std::span<ms::LatLon const> shape, std::span<ms::LatLon const> stops,
                                    double toleranceM)
{
  if (shape.size() < 2 || stops.empty())
    return {};

  std::vector<m2::PointD> line;
  line.reserve(shape.size());
  for (auto const & point : shape)
    line.push_back(mercator::FromLatLon(point));

  auto const places = PlaceStops(line, stops);
  if (places.empty())
    return {};

  std::vector<m2::PointD> kept = {places.front().m_point}, piece;
  FittedShape fitted;
  fitted.m_stopPoints = {0};
  auto const keep = [&kept](m2::PointD const & point)
  {
    if (point != kept.back())
      kept.push_back(point);
  };
  m2::SquaredDistanceFromSegmentToPoint distance;
  for (size_t s = 1; s < places.size(); ++s)
  {
    auto const & from = places[s - 1];
    auto const & to = places[s];
    piece = {from.m_point};
    piece.insert(piece.end(), line.begin() + from.m_segment + 1, line.begin() + to.m_segment + 1);
    piece.push_back(to.m_point);
    double const tolerance = toleranceM / MetersInMercator(stops[s].m_lat);
    for (auto first = piece.begin(), last = first; first != piece.end() - 1; first = last)
    {
      last = first + std::min<size_t>(kMaxPointsAtOnce, piece.end() - 1 - first);
      simpl::SimplifyDP(first, last, tolerance * tolerance, distance, keep);
    }
    fitted.m_stopPoints.push_back(static_cast<uint32_t>(kept.size() - 1));
  }
  if (kept.size() < 2)
    return {};

  fitted.m_points.reserve(kept.size());
  for (auto const & point : kept)
    fitted.m_points.push_back(mercator::ToLatLon(point));
  return fitted;
}
}  // namespace timetable

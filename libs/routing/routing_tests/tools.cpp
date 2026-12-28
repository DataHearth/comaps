#include "routing/routing_tests/tools.hpp"

#include "routing/routing_helpers.hpp"

#include "geometry/mercator.hpp"
#include "geometry/point_with_altitude.hpp"

namespace routing
{
void AsyncGuiThreadTestWithRoutingSession::InitRoutingSession()
{
  m_session = std::make_unique<routing::RoutingSession>();
  m_session->Init(nullptr /* pointCheckCallback */);
  m_session->SetRoutingSettings(routing::GetRoutingSettings(routing::VehicleType::Car));
  m_session->SetOnNewTurnCallback([this]() { ++m_onNewTurnCallbackCounter; });
}

void RouteSegmentsFrom(std::vector<Segment> const & segments, std::vector<m2::PointD> const & path,
                       std::vector<turns::TurnItem> const & turns,
                       std::vector<RouteSegment::RoadNameInfo> const & names, std::vector<RouteSegment> & routeSegments)
{
  size_t size = segments.size();
  if (size == 0)
    size = turns.size();
  if (size == 0)
    size = names.size();
  if (size == 0)
    size = path.size() - 1;

  ASSERT(segments.empty() || segments.size() == size, ());
  ASSERT(turns.empty() || turns.size() == size, ());
  ASSERT(names.empty() || names.size() == size, ());
  ASSERT(path.empty() || path.size() - 1 == size, ());

  for (size_t i = 0; i < size; ++i)
  {
    geometry::PointWithAltitude point;
    if (path.size() > 0)
      point = geometry::PointWithAltitude(path[i + 1], geometry::kDefaultAltitudeMeters);
    Segment segment({0, 0, 0, true});
    if (segments.size() > 0)
      segment = segments[i];
    turns::TurnItem turn;
    if (turns.size() > 0)
    {
      turn = turns[i];
      ASSERT(turn.m_index == i + 1, ());
    }
    RouteSegment::RoadNameInfo name;
    if (names.size() > 0)
      name = names[i];
    routeSegments.emplace_back(segment, turn, point, name, false);
  }
}

std::shared_ptr<Route> MakeCameraRoute(std::vector<double> const & lons,
                                       std::map<size_t, std::vector<RouteSegment::SpeedCamera>> const & cameras)
{
  auto const onEquator = [](double lon) { return mercator::FromLatLon(0.0, lon); };

  // The first point is doubled, since info about 1st point will be lost.
  std::vector<m2::PointD> geometry = {onEquator(lons.front())};
  for (double const lon : lons)
    geometry.push_back(onEquator(lon));

  std::vector<turns::TurnItem> turns;
  for (uint32_t i = 1; i < geometry.size(); ++i)
    turns.emplace_back(i, turns::CarDirection::None);
  turns.back().m_turn = turns::CarDirection::ReachedYourDestination;

  std::vector<RouteSegment> segments;
  RouteSegmentsFrom({}, geometry, turns, {}, segments);
  FillSegmentInfo(std::vector<double>(segments.size(), 0.0), segments);
  for (auto const & [idx, cams] : cameras)
    segments[idx].SetSpeedCameraInfo(std::vector<RouteSegment::SpeedCamera>(cams));

  auto route = std::make_shared<Route>("TestRouter", 0 /* route id */);
  route->SetRoutingSettings(GetRoutingSettings(VehicleType::Car));
  route->SetGeometry(geometry.begin(), geometry.end());
  route->SetSubroteAttrs(std::vector<Route::SubrouteAttrs>({Route::SubrouteAttrs(
      geometry::PointWithAltitude(geometry.front(), geometry::kDefaultAltitudeMeters),
      geometry::PointWithAltitude(geometry.back(), geometry::kDefaultAltitudeMeters), 0, segments.size())}));
  route->SetRouteSegments(std::move(segments));
  return route;
}
}  // namespace routing

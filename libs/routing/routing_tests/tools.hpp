#pragma once

#include "platform/platform_tests_support/async_gui_thread.hpp"

#include "routing/route.hpp"
#include "routing/routing_session.hpp"

#include <map>
#include <memory>
#include <vector>

namespace routing
{
class AsyncGuiThreadTest
{
  platform::tests_support::AsyncGuiThread m_asyncGuiThread;
};

class AsyncGuiThreadTestWithRoutingSession : public AsyncGuiThreadTest
{
public:
  void InitRoutingSession();

  std::unique_ptr<RoutingSession> m_session;
  size_t m_onNewTurnCallbackCounter = 0;
};

void RouteSegmentsFrom(std::vector<Segment> const & segments, std::vector<m2::PointD> const & path,
                       std::vector<turns::TurnItem> const & turns,
                       std::vector<RouteSegment::RoadNameInfo> const & names,
                       std::vector<RouteSegment> & routeSegments);

/// @param lons Longitudes of the route points on the equator.
/// @param cameras Keys are indices of route segments. Segment |i| ends at |lons[i]|.
std::shared_ptr<Route> MakeCameraRoute(std::vector<double> const & lons,
                                       std::map<size_t, std::vector<RouteSegment::SpeedCamera>> const & cameras);
}  // namespace routing

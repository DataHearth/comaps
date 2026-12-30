#pragma once

#include "map/transit/transit_display.hpp"
#include "map/transit_journeys.hpp"
#include "map/transit_networks_manager.hpp"

#include "timetable/journey.hpp"
#include "timetable/timetable.hpp"

#include "drape_frontend/route_shape.hpp"

#include "geometry/rect2d.hpp"

#include <optional>
#include <span>
#include <vector>

// What to draw for a journey with timetables.
struct JourneyDrawing
{
  bool operator==(JourneyDrawing const & rhs) const;

  // Empty when there is nothing to draw.
  std::vector<df::Subroute> m_subroutes;
  std::vector<TransitMarkInfo> m_marks;
  m2::RectD m_rect;
};

// What a ride refers to, every index checked.
struct JourneyRideData
{
  timetable::Timetable const & m_timetable;
  timetable::Route const & m_route;
  timetable::Trip const & m_trip;
  // From the one where the user boards to the one where they alight.
  std::span<timetable::PatternStop const> m_stops;
};

// nullopt for a ride that its network does not have.
std::optional<JourneyRideData> FindRide(timetable::JourneyRide const & ride,
                                        std::vector<TransitNetworksManager::JourneyNetwork> const & networks);

// |networks| is what JourneyRide::m_network refers to. A ride that its network does not have is left out.
JourneyDrawing BuildJourneyDrawing(timetable::Journey const & journey,
                                   std::vector<TransitNetworksManager::JourneyNetwork> const & networks);
// The selected journey or, without any, the whole way on foot.
JourneyDrawing BuildJourneyDrawing(TransitJourneys::View const & view);

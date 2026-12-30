#include "map/transit/journey_display.hpp"

#include "timetable/timetable.hpp"
#include "timetable/transit_mode.hpp"

#include "drape_frontend/color_constants.hpp"
#include "drape_frontend/route_renderer.hpp"

#include "geometry/latlon.hpp"
#include "geometry/mercator.hpp"
#include "geometry/point2d.hpp"

#include "base/math.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>

#include <utf8.h>

namespace
{
using JourneyNetworks = std::vector<TransitNetworksManager::JourneyNetwork>;

uint32_t constexpr kBlack = 0x000000;
uint32_t constexpr kWhite = 0xFFFFFF;
uint32_t constexpr kGrey = 0x808080;

int GetBrightness(uint32_t rgb)
{
  uint32_t const red = rgb >> 16, green = (rgb >> 8) & 0xFF, blue = rgb & 0xFF;
  return static_cast<int>((299 * red + 587 * green + 114 * blue) / 1000);
}

// How far the channels of a color may be from black or white, and still be lost on a map of that shade.
uint32_t constexpr kLostOnMap = 0x40;

// The colors of a line, or of a part of it, on a light map and on a dark one.
struct MapRgb
{
  bool operator==(MapRgb const &) const = default;
  df::ColorConstant Name() const { return df::GetRgbColorName(m_day, m_night); }

  uint32_t m_day, m_night;
};

// Only the outline of a line that has the shade of the map would be seen, and it is thin.
MapRgb GetLineRgb(uint32_t rgb)
{
  auto const [darkest, lightest] = std::minmax({rgb >> 16, (rgb >> 8) & 0xFF, rgb & 0xFF});
  return {darkest >= 0xFF - kLostOnMap ? kBlack : rgb, lightest <= kLostOnMap ? kWhite : rgb};
}

// What to draw around a line, and inside its circles: black or white, the one further from its color.
uint32_t GetOutlineRgb(uint32_t rgb)
{
  return GetBrightness(rgb) < 128 ? kWhite : kBlack;
}

MapRgb GetOutlineRgb(MapRgb rgb)
{
  return {GetOutlineRgb(rgb.m_day), GetOutlineRgb(rgb.m_night)};
}

// Inside a circle of two colors. Next to a dark one and a light one, neither black nor white may stand out from both.
uint32_t GetInnerRgb(uint32_t rgb1, uint32_t rgb2)
{
  auto const contrast = [&](uint32_t inner)
  {
    int const brightness = GetBrightness(inner);
    return std::min(std::abs(brightness - GetBrightness(rgb1)), std::abs(brightness - GetBrightness(rgb2)));
  };
  return std::ranges::max({kWhite, kBlack, kGrey}, {}, contrast);
}

MapRgb GetInnerRgb(MapRgb rgb1, MapRgb rgb2)
{
  return {GetInnerRgb(rgb1.m_day, rgb2.m_day), GetInnerRgb(rgb1.m_night, rgb2.m_night)};
}

bool IsInWorld(ms::LatLon const & p)
{
  // A comparison with a NaN may give anything with -ffast-math.
  return math::is_finite(p.m_lat) && math::is_finite(p.m_lon) && mercator::ValidLat(p.m_lat) &&
         mercator::ValidLon(p.m_lon);
}

// A ride of which every index was checked.
struct RideLine
{
  timetable::StopRef StopAt(size_t i) const { return {m_ride.m_network, m_stops[i].m_stop}; }
  ms::LatLon PositionAt(size_t i) const { return m_timetable.StopPos(m_stops[i].m_stop); }
  // Empty when it is not UTF-8.
  std::string NameAt(size_t i) const
  {
    auto const name = m_timetable.StopName(m_stops[i].m_stop);
    return utf8::is_valid(name.begin(), name.end()) ? std::string(name) : std::string();
  }

  timetable::Timetable const & m_timetable;
  timetable::JourneyRide const & m_ride;
  // From the one where the user boards to the one where they alight.
  std::span<timetable::PatternStop const> m_stops;
  timetable::Mode m_mode;
  MapRgb m_rgb;
  df::ColorConstant m_color, m_outlineColor;
  // Of what is under the symbol of the vehicle, which is white.
  df::ColorConstant m_symbolColor;
};

std::optional<RideLine> GetRideLine(timetable::JourneyRide const & ride, JourneyNetworks const & networks)
{
  auto const data = FindRide(ride, networks);
  if (!data)
    return {};
  // The file may hold more than 24 bits.
  uint32_t const rgb = data->m_route.m_color & 0xFFFFFF;
  auto const lineRgb = GetLineRgb(rgb);
  return RideLine{data->m_timetable,
                  ride,
                  data->m_stops,
                  timetable::ModeOfRouteType(data->m_route.m_type),
                  lineRgb,
                  lineRgb.Name(),
                  GetOutlineRgb(lineRgb).Name(),
                  df::GetRgbColorName(GetOutlineRgb(rgb) == kWhite ? rgb : kBlack)};
}

// Only what the textures of the map have.
std::string GetSymbolName(timetable::Mode mode)
{
  switch (mode)
  {
  case timetable::Mode::Metro: return kTransitSymbols.at(TransitType::Subway);
  case timetable::Mode::Rail: return kTransitSymbols.at(TransitType::Train);
  case timetable::Mode::Tram: return kTransitSymbols.at(TransitType::LightRail);
  default: return {};
  }
}

// Which of |points|, between two of them, the line comes back from over itself.
std::vector<size_t> FindHalfTurns(std::vector<m2::PointD> const & points, size_t start, size_t end)
{
  // With some margin over what df::GenerateJoinNormals() takes for a half-turn.
  double constexpr kHalfTurnCos = -0.9999;
  // The same points as df::ConstructLineSegments(), which leaves out the closer ones and works with floats.
  float constexpr kMinDistance = 1.0E-5f;

  std::vector<size_t> turns;
  size_t last = start;
  std::optional<m2::PointD> direction;
  for (size_t i = start + 1; i <= end; ++i)
  {
    m2::PointF const from(points[last]), to(points[i]);
    if (from.EqualDxDy(to, kMinDistance))
      continue;
    auto const next = m2::PointD(to - from).Normalize();
    if (direction && m2::DotProduct(*direction, next) < kHalfTurnCos)
      turns.push_back(last);
    direction = next;
    last = i;
  }
  return turns;
}

class JourneyDrawer
{
public:
  void AddWalk(std::span<ms::LatLon const> path)
  {
    static df::SubrouteStyle const kStyle(df::kRoutePedestrian, df::RoutePattern(4.0, 2.0));
    AddLine(path, kStyle);
  }

  void AddRide(RideLine const & line, bool continuesAtTheSameStop)
  {
    auto const board = line.PositionAt(0);
    AddWalk({&board, 1});

    // The path on to the stop |i| from the one before.
    auto const & ride = line.m_ride;
    bool const hasShape = line.m_timetable.ShapeBetween(ride.m_pattern, ride.m_boardPos, ride.m_alightPos).size() > 1;
    auto const pathTo = [&](size_t i) -> std::vector<ms::LatLon>
    {
      if (!hasShape)
        return {line.PositionAt(i - 1), line.PositionAt(i)};
      uint32_t const pos = ride.m_boardPos + static_cast<uint32_t>(i);
      return line.m_timetable.ShapeBetween(ride.m_pattern, pos - 1, pos);
    };

    // A walk goes on to where the line begins.
    auto const lineStart = pathTo(1).front();
    AddWalk({&lineStart, 1});

    if (!continuesAtTheSameStop)
      AddKeyStop(line, 0, GetSymbolName(line.m_mode));
    else if (IsInWorld(board))
      BoardAtLastStop(line);

    for (size_t i = 1; i < line.m_stops.size(); ++i)
    {
      auto const path = pathTo(i);
      AddLine(path, df::SubrouteStyle(line.m_color, line.m_outlineColor));
      if (i + 1 == line.m_stops.size() || !IsInWorld(path.back()))
        continue;
      auto const point = mercator::FromLatLon(path.back());
      AddMarker(point, line, kStopMarkerScale);
      TransitMarkInfo mark;
      mark.m_point = point;
      mark.m_undrawnName = line.NameAt(i);
      mark.m_color = line.m_color;
      m_drawing.m_marks.push_back(std::move(mark));
    }

    auto const alight = line.PositionAt(line.m_stops.size() - 1);
    AddWalk({&alight, 1});
    AddKeyStop(line, line.m_stops.size() - 1, {} /* symbolName */);
    m_lastRgb = line.m_rgb;
  }

  JourneyDrawing Finish()
  {
    if (m_points.size() < 2)
      return {};
    SplitWhereLineTurnsBack();
    m_subroute.m_routeType = df::RouteType::Transit;
    m_subroute.m_styleType = df::SubrouteStyleType::Multiple;
    m_subroute.m_polyline = m2::PolylineD(std::move(m_points));
    // The line is grey outside of these borders.
    m_subroute.m_headFakeDistance = -1.0;
    m_subroute.m_tailFakeDistance = m_length + 1.0;
    m_drawing.m_rect = m_subroute.m_polyline.GetLimitRect();
    m_drawing.m_subroutes.push_back(std::move(m_subroute));
    return std::move(m_drawing);
  }

private:
  void AddLine(std::span<ms::LatLon const> path, df::SubrouteStyle style)
  {
    // Each half-turn makes one more line to draw. No vehicle makes that many between two stops: the shape is damaged.
    size_t constexpr kMaxHalfTurns = 50;

    std::vector<m2::PointD> points;
    for (auto const & p : path)
      if (IsInWorld(p))
        points.push_back(mercator::FromLatLon(p));
    if (!points.empty() && FindHalfTurns(points, 0, points.size() - 1).size() > kMaxHalfTurns)
      points = {points.front(), points.back()};

    size_t const start = m_points.empty() ? 0 : m_points.size() - 1;
    for (auto const & point : points)
    {
      if (!m_points.empty())
      {
        if (AlmostEqualAbs(m_points.back(), point, mercator::kPointEqualityEps))
          continue;
        m_length += m_points.back().Length(point);
      }
      m_points.push_back(point);
    }
    if (m_points.size() < start + 2)
      return;
    style.m_startIndex = start;
    style.m_endIndex = m_points.size() - 1;
    m_subroute.AddStyle(style);
  }

  // Each style is drawn as a line of its own, which cannot be joined where it goes back over itself: to a stop beside
  // the street and back to it, into a dead end and out.
  void SplitWhereLineTurnsBack()
  {
    std::vector<df::SubrouteStyle> styles;
    for (auto style : m_subroute.m_style)
    {
      size_t const end = style.m_endIndex;
      for (size_t const turn : FindHalfTurns(m_points, style.m_startIndex, end))
      {
        style.m_endIndex = turn;
        styles.push_back(style);
        style.m_startIndex = turn;
      }
      style.m_endIndex = end;
      styles.push_back(std::move(style));
    }
    m_subroute.m_style = std::move(styles);
  }

  void AddMarker(m2::PointD const & point, RideLine const & line, float scale)
  {
    df::SubrouteMarker marker;
    marker.m_position = point;
    marker.m_distance = m_length;
    marker.m_colors = {line.m_color};
    marker.m_innerColor = line.m_outlineColor;
    marker.m_scale = scale;
    m_subroute.m_markers.push_back(std::move(marker));
  }

  void AddKeyStop(RideLine const & line, size_t stop, std::string symbolName)
  {
    auto const position = line.PositionAt(stop);
    if (!IsInWorld(position))
      return;
    auto const point = mercator::FromLatLon(position);
    AddMarker(point, line, kTransferMarkerScale);

    TransitMarkInfo mark;
    mark.m_type = TransitMarkInfo::Type::KeyStop;
    mark.m_point = point;
    mark.m_symbolName = std::move(symbolName);
    mark.m_color = line.m_symbolColor;
    if (auto name = line.NameAt(stop); !name.empty())
      mark.m_titles.emplace_back(std::move(name), df::ColorConstant());
    m_drawing.m_marks.push_back(std::move(mark));
  }

  // Where the previous ride ends.
  void BoardAtLastStop(RideLine const & line)
  {
    auto & marker = m_subroute.m_markers.back();
    if (m_lastRgb != line.m_rgb)
    {
      marker.m_colors.push_back(line.m_color);
      marker.m_innerColor = GetInnerRgb(m_lastRgb, line.m_rgb).Name();
    }
    auto & mark = m_drawing.m_marks.back();
    mark.m_symbolName = GetSymbolName(line.m_mode);
    mark.m_color = line.m_symbolColor;
  }

  JourneyDrawing m_drawing;
  df::Subroute m_subroute;
  std::vector<m2::PointD> m_points;
  // Of m_points, in mercator.
  double m_length = 0.0;
  // Of the previous ride.
  MapRgb m_lastRgb = {};
};

bool AreSame(df::Subroute const & a, df::Subroute const & b)
{
  // The operator of SubrouteStyle leaves the indices out.
  auto const isSameStyle = [](df::SubrouteStyle const & l, df::SubrouteStyle const & r)
  { return l == r && l.m_startIndex == r.m_startIndex && l.m_endIndex == r.m_endIndex; };
  return a.m_polyline == b.m_polyline && a.m_markers == b.m_markers &&
         std::ranges::equal(a.m_style, b.m_style, isSameStyle);
}
}  // namespace

bool JourneyDrawing::operator==(JourneyDrawing const & rhs) const
{
  return m_marks == rhs.m_marks && std::ranges::equal(m_subroutes, rhs.m_subroutes, AreSame);
}

std::optional<JourneyRideData> FindRide(timetable::JourneyRide const & ride, JourneyNetworks const & networks)
{
  if (ride.m_network >= networks.size() || !networks[ride.m_network].m_timetable)
    return {};
  auto const & tt = networks[ride.m_network].m_timetable->m_timetable;
  if (ride.m_pattern >= tt.PatternCount() || ride.m_boardPos >= ride.m_alightPos ||
      ride.m_alightPos >= tt.Pattern(ride.m_pattern).size())
  {
    return {};
  }
  auto const trips = tt.TripsOf(ride.m_pattern);
  if (ride.m_tripInPattern >= trips.size() || trips[ride.m_tripInPattern].m_route >= tt.Routes().size())
    return {};
  auto const & trip = trips[ride.m_tripInPattern];
  return JourneyRideData{tt, tt.Routes()[trip.m_route], trip,
                         tt.Pattern(ride.m_pattern).subspan(ride.m_boardPos, ride.m_alightPos - ride.m_boardPos + 1)};
}

JourneyDrawing BuildJourneyDrawing(timetable::Journey const & journey, JourneyNetworks const & networks)
{
  JourneyDrawer drawer;
  // Where the previous ride ends.
  std::optional<timetable::StopRef> lastStop;
  for (size_t i = 0; i < std::max(journey.m_walks.size(), journey.m_rides.size()); ++i)
  {
    if (i < journey.m_walks.size())
      drawer.AddWalk(journey.m_walks[i].m_path);

    auto const line = i < journey.m_rides.size() ? GetRideLine(journey.m_rides[i], networks) : std::nullopt;
    if (line)
      drawer.AddRide(*line, lastStop == line->StopAt(0));
    lastStop = line ? std::optional(line->StopAt(line->m_stops.size() - 1)) : std::nullopt;
  }
  return drawer.Finish();
}

JourneyDrawing BuildJourneyDrawing(TransitJourneys::View const & view)
{
  if (view.m_selected < view.m_journeys.size())
    return BuildJourneyDrawing(view.m_journeys[view.m_selected].m_journey, view.m_networks);
  if (!view.m_walkOnly)
    return {};
  JourneyDrawer drawer;
  drawer.AddWalk(view.m_walkOnly->m_points);
  return drawer.Finish();
}

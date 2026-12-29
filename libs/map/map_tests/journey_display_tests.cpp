#include "testing/testing.hpp"

#include "map/transit/journey_display.hpp"
#include "map/transit/transit_display.hpp"
#include "map/transit_journeys.hpp"
#include "map/transit_networks_manager.hpp"

#include "timetable/journey.hpp"
#include "timetable/timetable.hpp"
#include "timetable/timetable_builder.hpp"
#include "timetable/timetable_tests_support/journey_network.hpp"

#include "drape_frontend/color_constants.hpp"
#include "drape_frontend/line_shape_helper.hpp"
#include "drape_frontend/route_renderer.hpp"
#include "drape_frontend/route_shape.hpp"

#include "indexer/map_style.hpp"
#include "indexer/map_style_reader.hpp"

#include "drape/color.hpp"
#include "drape/glsl_func.hpp"

#include "geometry/latlon.hpp"
#include "geometry/mercator.hpp"
#include "geometry/point2d.hpp"

#include "base/scope_guard.hpp"

#include <cstdint>
#include <cstdlib>
#include <limits>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace journey_display_tests
{
using namespace timetable;
using namespace timetable::tests_support;
using JourneyNetwork = TransitNetworksManager::JourneyNetwork;
using Points = std::vector<ms::LatLon>;
using MarkType = TransitMarkInfo::Type;

RouteIdx constexpr kMetro = 0;
RouteIdx constexpr kBus = 1;
// Without colour.
RouteIdx constexpr kPlainBus = 2;
RouteIdx constexpr kBlackBus = 3;

ms::LatLon constexpr kStart(43.5990, 1.4390);
ms::LatLon constexpr kFinish(43.6210, 1.4430);

TimetableBuilder Lines()
{
  TimetableBuilder b;
  b.SetAgency("Test", "Etc/GMT-1");
  b.AddRoute({"A", "A", "Line A", 0xE2001A, 0xFFFFFF, 1});
  b.AddRoute({"41", "41", "Line 41", 0x00963F, 0xFFFFFF, 3});
  b.AddRoute({"42", "42", "Line 42"});
  b.AddRoute({"43", "43", "Line 43", 0x000000, 0xFFFFFF, 3});
  b.AddServiceDate(b.AddService("WK"), Date{2026, 12, 14});
  b.AddStop({"A", "Capitole", {43.6000, 1.4400}});
  b.AddStop({"B", "Jean Jaurès", {43.6100, 1.4400}});
  b.AddStop({"C", "Jeanne d'Arc", {43.6100, 1.4410}});
  b.AddStop({"D", "Minimes", {43.6200, 1.4410}});
  return b;
}

PatternIdx AddLine(TimetableBuilder & b, RouteIdx route, std::vector<StopIdx> const & stops)
{
  std::vector<StopTime> times;
  uint32_t sec = Sec(8, 0);
  for (StopIdx const stop : stops)
  {
    times.push_back({stop, sec, sec, false});
    sec += 300;
  }
  return b.AddTrip("", "", route, 0 /* service */, times);
}

JourneyNetwork Load(TimetableBuilder b)
{
  JourneyNetwork network;
  network.m_timetable = std::make_shared<TransitNetworksManager::LoadedTimetable>(b.Build());
  return network;
}

JourneyRide Ride(PatternIdx pattern, uint32_t boardPos, uint32_t alightPos, uint32_t network = 0)
{
  JourneyRide ride{};
  ride.m_network = network;
  ride.m_pattern = pattern;
  ride.m_boardPos = boardPos;
  ride.m_alightPos = alightPos;
  return ride;
}

JourneyWalk Walk(Points path)
{
  JourneyWalk walk;
  walk.m_estimated = false;
  walk.m_path = std::move(path);
  return walk;
}

// In [style.m_startIndex, style.m_endIndex] of the only subroute.
void TestLine(JourneyDrawing const & drawing, size_t style, Points const & expected)
{
  TEST_EQUAL(drawing.m_subroutes.size(), 1, ());
  auto const & subroute = drawing.m_subroutes[0];
  TEST_LESS(style, subroute.m_style.size(), ());
  size_t const first = subroute.m_style[style].m_startIndex;
  size_t const last = subroute.m_style[style].m_endIndex;
  TEST_LESS(last, subroute.m_polyline.GetSize(), ());
  TEST_EQUAL(last - first + 1, expected.size(), (style, subroute.m_polyline));
  for (size_t i = 0; i < expected.size(); ++i)
  {
    TEST(AlmostEqualAbs(subroute.m_polyline.GetPoint(first + i), mercator::FromLatLon(expected[i]), 1e-6),
         (style, i, subroute.m_polyline));
  }
}

void TestIsWalk(JourneyDrawing const & drawing, size_t style)
{
  auto const & s = drawing.m_subroutes.at(0).m_style.at(style);
  TEST_EQUAL(s.m_color, df::kRoutePedestrian, ());
  TEST(s.m_pattern == df::RoutePattern(4.0, 2.0), ());
}

void TestIsRide(JourneyDrawing const & drawing, size_t style, uint32_t rgb, uint32_t outlineRgb = 0xFFFFFF)
{
  auto const & s = drawing.m_subroutes.at(0).m_style.at(style);
  TEST_EQUAL(s.m_color, df::GetRgbColorName(rgb), ());
  TEST_EQUAL(s.m_outlineColor, df::GetRgbColorName(outlineRgb), ());
  TEST(!s.m_pattern.m_isDashed, ());
}

MapStyle constexpr kDay = MapStyleWalkingLight, kNight = MapStyleWalkingDark;

uint32_t RgbIn(MapStyle style, df::ColorConstant const & name)
{
  auto const before = GetStyleReader().GetCurrentStyle();
  SCOPE_GUARD(restoreStyle, [before] { GetStyleReader().SetCurrentStyle(before); });
  GetStyleReader().SetCurrentStyle(style);
  auto const color = df::GetColorConstant(name);
  return uint32_t{color.GetRed()} << 16 | uint32_t{color.GetGreen()} << 8 | color.GetBlue();
}

std::string NameOf(TransitMarkInfo const & mark)
{
  TEST_LESS_OR_EQUAL(mark.m_titles.size(), 1, ());
  return mark.m_titles.empty() ? std::string() : mark.m_titles[0].m_text;
}

std::vector<std::string> NamesOf(JourneyDrawing const & drawing)
{
  std::vector<std::string> names;
  for (auto const & mark : drawing.m_marks)
    names.push_back(NameOf(mark));
  return names;
}

// The styles are drawn one by one, and a join between two opposite segments of one is an error of the library.
void TestIsDrawable(JourneyDrawing const & drawing)
{
  TEST_EQUAL(drawing.m_subroutes.size(), 1, ());
  auto const & subroute = drawing.m_subroutes[0];
  size_t start = 0;
  for (auto const & style : subroute.m_style)
  {
    TEST_EQUAL(style.m_startIndex, start, ("the line has no hole"));
    TEST_LESS(start, style.m_endIndex, ());
    std::vector<df::LineSegment> segments;
    df::ConstructLineSegments(subroute.m_polyline.ExtractSegment(start, style.m_endIndex), {}, segments);
    for (size_t i = 1; i < segments.size(); ++i)
      TEST_GREATER(glsl::dot(segments[i - 1].m_leftBaseNormal, segments[i].m_leftBaseNormal), -1.0f + 1e-5f,
                   (start, i));
    start = style.m_endIndex;
  }
  TEST_EQUAL(start + 1, subroute.m_polyline.GetSize(), ());
}

UNIT_TEST(JourneyDrawing_RgbColor)
{
  auto const name = df::GetRgbColorName(0xE2001A);
  TEST_EQUAL(name, "rgb_e2001a", ());
  TEST_EQUAL(df::GetColorConstant(name), dp::Color(0xE2, 0x00, 0x1A, 0xFF), ());
  TEST_EQUAL(df::GetColorConstant(df::GetRgbColorName(0x00000A)), dp::Color(0x00, 0x00, 0x0A, 0xFF), ());
  // A timetable file may hold any number.
  TEST_EQUAL(df::GetRgbColorName(0xFFE2001A), name, ());

  auto const byStyle = df::GetRgbColorName(0x000001, 0xFFFFFE);
  TEST_EQUAL(byStyle, "rgb_000001_fffffe", ());
  TEST_EQUAL(RgbIn(kDay, byStyle), 0x000001, ());
  TEST_EQUAL(RgbIn(kNight, byStyle), 0xFFFFFE, ());
  TEST_EQUAL(df::GetRgbColorName(0xE2001A, 0xE2001A), name, ());
}

UNIT_TEST(JourneyDrawing_WalkRideWalk)
{
  auto b = Lines();
  auto const line = AddLine(b, kMetro, {kStopA, kStopB, kStopD});
  Points const shape = {{43.6001, 1.4401}, {43.6050, 1.4450}, {43.6101, 1.4401}, {43.6150, 1.4390}, {43.6201, 1.4411}};
  TEST(b.SetPatternShape(line, shape, {0, 2, 4}), ());
  std::vector const networks = {Load(std::move(b))};

  ms::LatLon constexpr kCorner(43.5995, 1.4395);
  Journey journey;
  journey.m_walks = {Walk({kStart, kCorner, {43.6000, 1.4400}}), Walk({{43.6200, 1.4410}, kFinish})};
  journey.m_rides = {Ride(line, 0, 2)};
  auto const drawing = BuildJourneyDrawing(journey, networks);

  TEST_EQUAL(drawing.m_subroutes.size(), 1, ());
  auto const & subroute = drawing.m_subroutes[0];
  TEST(subroute.m_routeType == df::RouteType::Transit, ());
  TEST(subroute.m_styleType == df::SubrouteStyleType::Multiple, ());
  TEST_EQUAL(subroute.m_style.size(), 3, ());
  // The walks go on to the line.
  TestIsWalk(drawing, 0);
  TestLine(drawing, 0, {kStart, kCorner, {43.6000, 1.4400}, shape.front()});
  TestIsRide(drawing, 1, 0xE2001A);
  TestLine(drawing, 1, shape);
  TestIsWalk(drawing, 2);
  TestLine(drawing, 2, {shape.back(), {43.6200, 1.4410}, kFinish});
  // Outside of these borders the line is grey.
  TEST_LESS(subroute.m_headFakeDistance, 0.0, ());
  TEST_GREATER(subroute.m_tailFakeDistance, subroute.m_polyline.GetLength(), ());

  TEST_EQUAL(NamesOf(drawing), std::vector<std::string>({"Capitole", "", "Minimes"}), ());
  TEST(drawing.m_marks[0].m_type == MarkType::KeyStop, ());
  TEST_EQUAL(drawing.m_marks[0].m_symbolName, "transit_subway", ());
  TEST_EQUAL(drawing.m_marks[0].m_color, df::GetRgbColorName(0xE2001A), ());
  TEST(drawing.m_marks[1].m_type == MarkType::Stop, ());
  TEST_EQUAL(drawing.m_marks[1].m_undrawnName, "Jean Jaurès", ("known, but not on the map"));
  TEST(drawing.m_marks[2].m_type == MarkType::KeyStop, ());

  // The stop on the way is a point of the line.
  TEST_EQUAL(subroute.m_markers.size(), 3, ());
  TEST(AlmostEqualAbs(subroute.m_markers[0].m_position, mercator::FromLatLon({43.6000, 1.4400}), 1e-6), ());
  TEST(AlmostEqualAbs(subroute.m_markers[1].m_position, mercator::FromLatLon(shape[2]), 1e-6), ());
  TEST(AlmostEqualAbs(subroute.m_markers[2].m_position, mercator::FromLatLon({43.6200, 1.4410}), 1e-6), ());

  auto const limits = subroute.m_polyline.GetLimitRect();
  TEST(limits.IsValid(), ());
  TEST(drawing.m_rect == limits, ());

  // Only a part of the line.
  journey.m_rides = {Ride(line, 1, 2)};
  TestLine(BuildJourneyDrawing(journey, networks), 1, {shape[2], shape[3], shape[4]});
}

UNIT_TEST(JourneyDrawing_WithoutShape)
{
  auto b = Lines();
  auto const line = AddLine(b, kBus, {kStopA, kStopB, kStopC, kStopD});
  auto const plain = AddLine(b, kPlainBus, {kStopA, kStopB});
  std::vector const networks = {Load(std::move(b))};

  Journey journey;
  journey.m_walks.resize(2);
  journey.m_rides = {Ride(line, 0, 3)};
  auto const drawing = BuildJourneyDrawing(journey, networks);
  TEST_EQUAL(drawing.m_subroutes.at(0).m_style.size(), 1, ());
  TestIsRide(drawing, 0, 0x00963F);
  TestLine(drawing, 0, {{43.6000, 1.4400}, {43.6100, 1.4400}, {43.6100, 1.4410}, {43.6200, 1.4410}});
  TEST_EQUAL(NamesOf(drawing), std::vector<std::string>({"Capitole", "", "", "Minimes"}), ());
  // The map has no symbol of a bus for it.
  TEST(drawing.m_marks[0].m_symbolName.empty(), ());

  // White, which cannot be seen by day without its outline.
  journey.m_rides = {Ride(plain, 0, 1)};
  TEST_EQUAL(BuildJourneyDrawing(journey, networks).m_subroutes.at(0).m_style.at(0).m_color,
             df::GetRgbColorName(0x000000, 0xFFFFFF), ("without color"));
}

// The outline stands out from the color. A line without a hue takes the other end of the greys on a map that would hide
// it: of its two thin outlines alone, nobody would see that they are a line.
UNIT_TEST(JourneyDrawing_Outline)
{
  uint32_t constexpr kBlack = 0x000000, kWhite = 0xFFFFFF, kPaleYellow = 0xFFF6A0, kNavy = 0x000080;
  struct Colors
  {
    uint32_t m_rgb;
    uint32_t m_day, m_dayOutline;
    uint32_t m_night, m_nightOutline;
    uint32_t m_symbol;
  };
  for (auto const & [rgb, day, dayOutline, night, nightOutline, symbol] : {
           Colors{kBlack, kBlack, kWhite, kWhite, kBlack, kBlack},
           Colors{0x303438, 0x303438, kWhite, kWhite, kBlack, 0x303438},
           Colors{kWhite, kBlack, kWhite, kWhite, kBlack, kBlack},
           Colors{0xDCDCDC, kBlack, kWhite, 0xDCDCDC, kBlack, kBlack},
           Colors{0x808080, 0x808080, kBlack, 0x808080, kBlack, kBlack},
           Colors{kNavy, kNavy, kWhite, kNavy, kWhite, kNavy},
           Colors{kPaleYellow, kPaleYellow, kBlack, kPaleYellow, kBlack, kBlack},
           Colors{0xE2001A, 0xE2001A, kWhite, 0xE2001A, kWhite, 0xE2001A},
           Colors{0x0000FF, 0x0000FF, kWhite, 0x0000FF, kWhite, 0x0000FF},
           Colors{0x00FF00, 0x00FF00, kBlack, 0x00FF00, kBlack, kBlack},
       })
  {
    TimetableBuilder b;
    b.SetAgency("Test", "Etc/GMT-1");
    b.AddRoute({"1", "1", "Line 1", rgb, 0xFFFFFF, 2});
    b.AddServiceDate(b.AddService("WK"), Date{2026, 12, 14});
    for (std::string const name : {"A", "B", "C"})
      b.AddStop({name, name, {43.60 + 0.01 * (name[0] - 'A'), 1.44}});
    AddLine(b, 0, {0, 1, 2});
    Journey journey;
    journey.m_walks.resize(2);
    journey.m_rides = {Ride(0, 0, 2)};
    auto const drawing = BuildJourneyDrawing(journey, {Load(std::move(b))});
    auto const & style = drawing.m_subroutes.at(0).m_style.at(0);
    TEST_EQUAL(RgbIn(kDay, style.m_color), day, (rgb));
    TEST_EQUAL(RgbIn(kDay, style.m_outlineColor), dayOutline, (rgb));
    TEST_EQUAL(RgbIn(kNight, style.m_color), night, (rgb));
    TEST_EQUAL(RgbIn(kNight, style.m_outlineColor), nightOutline, (rgb));
    for (auto const & marker : drawing.m_subroutes[0].m_markers)
    {
      TEST_EQUAL(marker.m_colors, std::vector<df::ColorConstant>({style.m_color}), ());
      TEST_EQUAL(marker.m_innerColor, style.m_outlineColor, ());
    }
    // The symbol on it is white, whatever the style of the map.
    TEST_EQUAL(drawing.m_marks[0].m_color, df::GetRgbColorName(symbol), ());
  }
}

UNIT_TEST(JourneyDrawing_TransferAtTheSameStop)
{
  auto b = Lines();
  auto const first = AddLine(b, kMetro, {kStopA, kStopB});
  auto const second = AddLine(b, kBus, {kStopB, kStopD});
  auto const bus = AddLine(b, kBus, {kStopC, kStopB});
  auto const metro = AddLine(b, kMetro, {kStopB, kStopA});
  // Each with stops of its own: a pattern is shared by the lines that have the same ones.
  auto const white = AddLine(b, kPlainBus, {kStopB, kStopC});
  auto const toBlack = AddLine(b, kPlainBus, {kStopD, kStopB});
  auto const black = AddLine(b, kBlackBus, {kStopB, kStopC, kStopD});
  std::vector const networks = {Load(std::move(b))};

  Journey journey;
  journey.m_walks.resize(3);
  journey.m_rides = {Ride(first, 0, 1), Ride(second, 0, 1)};
  auto const drawing = BuildJourneyDrawing(journey, networks);
  TEST_EQUAL(NamesOf(drawing), std::vector<std::string>({"Capitole", "Jean Jaurès", "Minimes"}), ());
  TEST_EQUAL(drawing.m_subroutes.at(0).m_style.size(), 2, ());
  auto const & markers = drawing.m_subroutes[0].m_markers;
  TEST_EQUAL(markers.size(), 3, ());
  TEST_EQUAL(markers[1].m_colors,
             std::vector<df::ColorConstant>({df::GetRgbColorName(0xE2001A), df::GetRgbColorName(0x00963F)}), ());
  TEST(drawing.m_marks[1].m_symbolName.empty(), ("no symbol of a bus"));

  // The stop is also where the metro is boarded.
  journey.m_rides = {Ride(bus, 0, 1), Ride(metro, 0, 1)};
  auto const toMetro = BuildJourneyDrawing(journey, networks);
  TEST_EQUAL(NamesOf(toMetro), std::vector<std::string>({"Jeanne d'Arc", "Jean Jaurès", "Capitole"}), ());
  TEST(toMetro.m_marks[0].m_symbolName.empty(), ());
  TEST_EQUAL(toMetro.m_marks[1].m_symbolName, "transit_subway", ());
  TEST_EQUAL(toMetro.m_marks[1].m_color, df::GetRgbColorName(0xE2001A), ());
  TEST_EQUAL(toMetro.m_subroutes.at(0).m_markers.at(1).m_colors,
             std::vector<df::ColorConstant>({df::GetRgbColorName(0x00963F), df::GetRgbColorName(0xE2001A)}), ());

  // The inside is neither like one half nor like the other.
  journey.m_rides = {Ride(bus, 0, 1), Ride(white, 0, 1)};
  TEST_EQUAL(BuildJourneyDrawing(journey, networks).m_subroutes.at(0).m_markers.at(1).m_innerColor,
             df::GetRgbColorName(0xFFFFFF, 0x000000), ("dark, then white, which is black by day"));
  journey.m_rides = {Ride(toBlack, 0, 1), Ride(black, 0, 1)};
  TEST_EQUAL(BuildJourneyDrawing(journey, networks).m_subroutes.at(0).m_markers.at(1).m_innerColor,
             df::GetRgbColorName(0xFFFFFF, 0x000000), ("white, then black: the same on both maps"));
}

UNIT_TEST(JourneyDrawing_TurnsBack)
{
  auto b = Lines();
  auto const metro = AddLine(b, kMetro, {kStopA, kStopB});
  auto const bus = AddLine(b, kBus, {kStopB, kStopD});
  auto const metroBack = AddLine(b, kMetro, {kStopB, kStopA});
  auto const deadEnd = AddLine(b, kBus, {kStopA, kStopB, kStopD});
  auto const plain = AddLine(b, kPlainBus, {kStopA, kStopC});
  auto const plainBack = AddLine(b, kPlainBus, {kStopC, kStopA});
  // On the street, next to the stop B.
  ms::LatLon constexpr kStreet(43.6100, 1.4402);
  TEST(b.SetPatternShape(metro, {{43.6000, 1.4402}, kStreet}, {0, 1}), ());
  TEST(b.SetPatternShape(bus, {kStreet, {43.6200, 1.4402}}, {0, 1}), ());
  TEST(b.SetPatternShape(metroBack, {kStreet, {43.6000, 1.4402}}, {0, 1}), ());
  ms::LatLon constexpr kEnd(43.6100, 1.4500);
  TEST(b.SetPatternShape(deadEnd, {{43.6000, 1.4402}, kStreet, kEnd, kStreet, {43.6200, 1.4402}}, {0, 2, 4}), ());
  std::vector const networks = {Load(std::move(b))};
  ms::LatLon constexpr kPosA(43.6000, 1.4400), kPosB(43.6100, 1.4400), kPosC(43.6100, 1.4410);

  // To the stop and back to the street.
  Journey journey;
  journey.m_walks.resize(3);
  journey.m_rides = {Ride(metro, 0, 1), Ride(bus, 0, 1)};
  auto drawing = BuildJourneyDrawing(journey, networks);
  TestIsDrawable(drawing);
  TEST_EQUAL(drawing.m_subroutes[0].m_style.size(), 6, ());
  TestIsRide(drawing, 1, 0xE2001A);
  TestIsWalk(drawing, 2);
  TestLine(drawing, 2, {kStreet, kPosB});
  TestIsWalk(drawing, 3);
  TestLine(drawing, 3, {kPosB, kStreet});
  TestIsRide(drawing, 4, 0x00963F);
  TEST_EQUAL(drawing.m_subroutes[0].m_markers.size(), 3, ());

  // The same line in the other direction.
  journey.m_rides = {Ride(metro, 0, 1), Ride(metroBack, 0, 1)};
  TestIsDrawable(BuildJourneyDrawing(journey, networks));
  journey.m_rides = {Ride(plain, 0, 1), Ride(plainBack, 0, 1)};
  drawing = BuildJourneyDrawing(journey, networks);
  TestIsDrawable(drawing);
  TEST_EQUAL(drawing.m_subroutes[0].m_style.size(), 2, ());
  TestLine(drawing, 0, {kPosA, kPosC});
  TestLine(drawing, 1, {kPosC, kPosA});

  // One line, into a dead end and out.
  journey.m_walks.resize(2);
  journey.m_rides = {Ride(deadEnd, 0, 2)};
  drawing = BuildJourneyDrawing(journey, networks);
  TestIsDrawable(drawing);
  TEST_EQUAL(drawing.m_subroutes[0].m_style.size(), 4, ());
  TestLine(drawing, 1, {{43.6000, 1.4402}, kStreet, kEnd});
  TestLine(drawing, 2, {kEnd, kStreet, {43.6200, 1.4402}});

  // On foot. The points closer than a metre are left out by the library.
  journey.m_rides.clear();
  journey.m_walks = {Walk({kStreet, kEnd, {43.610004, 1.4500}, kStreet, kPosA})};
  drawing = BuildJourneyDrawing(journey, networks);
  TestIsDrawable(drawing);
  TEST_EQUAL(drawing.m_subroutes[0].m_style.size(), 2, ());
  TestIsWalk(drawing, 0);
  TestIsWalk(drawing, 1);

  // A damaged line that only goes to and fro is drawn straight.
  for (bool const isDamaged : {false, true})
  {
    Points toAndFro = {kPosA};
    for (size_t i = 0; i < (isDamaged ? 20000 : 50); ++i)
      toAndFro.push_back(i % 2 == 0 ? kStreet : kEnd);
    toAndFro.push_back(kPosC);
    journey.m_walks = {Walk(toAndFro)};
    drawing = BuildJourneyDrawing(journey, networks);
    TestIsDrawable(drawing);
    TEST_EQUAL(drawing.m_subroutes[0].m_style.size(), isDamaged ? 1 : 50, ());
    if (isDamaged)
      TestLine(drawing, 0, {kPosA, kPosC});
  }

  // A turn like any other.
  journey.m_walks = {Walk({kPosA, kPosB, kPosC, {43.6000, 1.4410}, {43.6090, 1.4420}})};
  TEST_EQUAL(BuildJourneyDrawing(journey, networks).m_subroutes[0].m_style.size(), 1, ());
}

// Where a line of the first color ends and one of the second begins.
df::SubrouteMarker MarkerOfTransfer(uint32_t firstRgb, uint32_t secondRgb)
{
  TimetableBuilder b;
  b.SetAgency("Test", "Etc/GMT-1");
  b.AddRoute({"1", "1", "Line 1", firstRgb, 0xFFFFFF, 2});
  b.AddRoute({"2", "2", "Line 2", secondRgb, 0xFFFFFF, 2});
  b.AddServiceDate(b.AddService("WK"), Date{2026, 12, 14});
  for (std::string const name : {"A", "B", "C"})
    b.AddStop({name, name, {43.60 + 0.01 * (name[0] - 'A'), 1.44}});
  auto const first = AddLine(b, 0, {0, 1});
  auto const second = AddLine(b, 1, {1, 2});
  Journey journey;
  journey.m_walks.resize(3);
  journey.m_rides = {Ride(first, 0, 1), Ride(second, 0, 1)};
  return BuildJourneyDrawing(journey, {Load(std::move(b))}).m_subroutes.at(0).m_markers.at(1);
}

int Brightness(uint32_t rgb)
{
  return static_cast<int>((299 * (rgb >> 16) + 587 * ((rgb >> 8) & 0xFF) + 114 * (rgb & 0xFF)) / 1000);
}

UNIT_TEST(JourneyDrawing_InsideOfATransfer)
{
  uint32_t constexpr kBlack = 0x000000, kWhite = 0xFFFFFF, kDarkGreen = 0x00602F;
  TEST_EQUAL(RgbIn(kDay, MarkerOfTransfer(kDarkGreen, 0xE2001A).m_innerColor), kWhite, ());
  TEST_EQUAL(RgbIn(kNight, MarkerOfTransfer(kWhite, 0xFFCD00).m_innerColor), kBlack, ());

  uint32_t const colors[] = {kBlack, kWhite, kDarkGreen, 0x808080, 0xE2001A, 0xFFCD00, 0x0000FF, 0x404040, 0xC0C0C0};
  for (uint32_t const first : colors)
  {
    for (uint32_t const second : colors)
    {
      if (first == second)
        continue;
      auto const marker = MarkerOfTransfer(first, second);
      TEST(!marker.m_colors.empty(), (first, second));
      for (auto const style : {kDay, kNight})
      {
        auto const inner = Brightness(RgbIn(style, marker.m_innerColor));
        for (auto const & half : marker.m_colors)
          TEST_GREATER(std::abs(inner - Brightness(RgbIn(style, half))), 60, (first, second, style));
      }
    }
  }
}

UNIT_TEST(JourneyDrawing_TransferOnFootBetweenNetworks)
{
  auto metro = Lines();
  auto const first = AddLine(metro, kMetro, {kStopA, kStopB});
  auto bus = Lines();
  auto const second = AddLine(bus, kBus, {kStopC, kStopD});
  // The same number as the stop where the first ride ends.
  auto const sameNumber = AddLine(bus, kBus, {kStopB, kStopD});
  std::vector const networks = {Load(std::move(metro)), Load(std::move(bus))};

  // No map there: the path is a straight line.
  Journey journey;
  journey.m_walks.resize(3);
  journey.m_walks[1].m_path = {{43.6100, 1.4400}, {43.6100, 1.4410}};
  TEST(journey.m_walks[1].m_estimated, ());
  journey.m_rides = {Ride(first, 0, 1), Ride(second, 0, 1, 1 /* network */)};
  auto const drawing = BuildJourneyDrawing(journey, networks);
  TEST_EQUAL(drawing.m_subroutes.at(0).m_style.size(), 3, ());
  TestIsRide(drawing, 0, 0xE2001A);
  TestIsWalk(drawing, 1);
  TestLine(drawing, 1, {{43.6100, 1.4400}, {43.6100, 1.4410}});
  TestIsRide(drawing, 2, 0x00963F);
  TEST_EQUAL(NamesOf(drawing), std::vector<std::string>({"Capitole", "Jean Jaurès", "Jeanne d'Arc", "Minimes"}), ());

  journey.m_walks[1] = {};
  TEST_EQUAL(BuildJourneyDrawing(journey, networks).m_subroutes[0].m_style.size(), 3, ("without path"));

  journey.m_rides[1] = Ride(sameNumber, 0, 1, 1 /* network */);
  TEST_EQUAL(BuildJourneyDrawing(journey, networks).m_marks.size(), 4, ("another stop"));
}

UNIT_TEST(JourneyDrawing_WalkThroughAnIntermediatePoint)
{
  auto b = Lines();
  auto const first = AddLine(b, kMetro, {kStopA, kStopB});
  auto const second = AddLine(b, kBus, {kStopC, kStopD});
  std::vector const networks = {Load(std::move(b))};

  ms::LatLon constexpr kVia(43.6150, 1.4300);
  Journey journey;
  journey.m_walks = {Walk({}), Walk({{43.6100, 1.4400}, kVia, kVia, {43.6100, 1.4410}}), Walk({})};
  journey.m_walks[1].m_vias = {0};
  journey.m_rides = {Ride(first, 0, 1), Ride(second, 0, 1)};
  TestLine(BuildJourneyDrawing(journey, networks), 1, {{43.6100, 1.4400}, kVia, {43.6100, 1.4410}});
}

UNIT_TEST(JourneyDrawing_BrokenData)
{
  auto constexpr kTooMuch = std::numeric_limits<uint32_t>::max();
  double constexpr kNan = std::numeric_limits<double>::quiet_NaN();
  auto b = Lines();
  b.AddStop({"N", "Nowhere", {kNan, 1.44}});
  b.AddStop({"L", "Bagatell\xE9", {43.6300, 1.4410}});
  auto const line = AddLine(b, kBus, {kStopA, kStopB});
  auto const nowhere = AddLine(b, kBus, {kStopA, 4, kStopB});
  auto const fromNowhere = AddLine(b, kBus, {4, kStopB, kStopD});
  auto const toNowhere = AddLine(b, kMetro, {kStopA, 4});
  auto const inNowhere = AddLine(b, kBus, {4, 4});
  auto const outOfNowhere = AddLine(b, kPlainBus, {4, kStopD});
  auto const latin1 = AddLine(b, kBus, {kStopA, 5});
  auto const throughLatin1 = AddLine(b, kBus, {kStopA, 5, kStopB});
  std::vector networks = {Load(std::move(b)), JourneyNetwork{}};

  Journey journey;
  journey.m_walks = {Walk({kStart, {43.6000, 1.4400}}), Walk({{43.6200, 1.4410}, kFinish})};

  std::vector<JourneyRide> wrong = {Ride(line, 0, 1, 1 /* network */),
                                    Ride(line, 0, 1, 2 /* network */),
                                    Ride(kTooMuch, 0, 1),
                                    Ride(line, 0, 2),
                                    Ride(line, 0, kTooMuch),
                                    Ride(line, 1, 0),
                                    Ride(line, 1, 1),
                                    Ride(line, 0, 1)};
  wrong.back().m_tripInPattern = 1;
  for (size_t i = 0; i < wrong.size(); ++i)
  {
    journey.m_rides = {wrong[i]};
    TEST(!FindRide(wrong[i], networks), (i));
    auto const drawing = BuildJourneyDrawing(journey, networks);
    // The walks are still there.
    TEST_EQUAL(drawing.m_subroutes.size(), 1, (i));
    TEST_EQUAL(drawing.m_subroutes[0].m_style.size(), 1, (i));
    TestIsWalk(drawing, 0);
    TEST(drawing.m_marks.empty(), (i));
  }

  auto const testIsDrawn = [](JourneyDrawing const & drawing)
  {
    TEST_EQUAL(drawing.m_subroutes.size(), 1, ());
    auto const & subroute = drawing.m_subroutes[0];
    for (auto const & p : subroute.m_polyline.GetPoints())
      TEST(mercator::Bounds::FullRect().IsPointInside(p), (p));
    for (auto const & marker : subroute.m_markers)
      TEST(mercator::Bounds::FullRect().IsPointInside(marker.m_position), ());
    for (auto const & mark : drawing.m_marks)
      TEST(mercator::Bounds::FullRect().IsPointInside(mark.m_point), ());
  };
  for (auto const & ride : {Ride(nowhere, 0, 2), Ride(fromNowhere, 0, 2)})
  {
    journey.m_rides = {ride};
    testIsDrawn(BuildJourneyDrawing(journey, networks));
  }

  // The transfers have no place, and a circle has two colors at most.
  auto twoTransfers = journey;
  twoTransfers.m_rides = {Ride(toNowhere, 0, 1), Ride(inNowhere, 0, 1), Ride(outOfNowhere, 0, 1)};
  auto const drawing = BuildJourneyDrawing(twoTransfers, networks);
  testIsDrawn(drawing);
  for (auto const & marker : drawing.m_subroutes[0].m_markers)
    TEST_EQUAL(marker.m_colors.size(), 1, ());

  // Not UTF-8: no name.
  journey.m_rides = {Ride(latin1, 0, 1)};
  TEST_EQUAL(NamesOf(BuildJourneyDrawing(journey, networks)), std::vector<std::string>({"Capitole", ""}), ());
  journey.m_rides = {Ride(throughLatin1, 0, 2)};
  TEST_EQUAL(BuildJourneyDrawing(journey, networks).m_marks.at(1).m_undrawnName, "", ());

  // As many walks as one likes.
  journey.m_rides = {Ride(line, 0, 1)};
  journey.m_walks.clear();
  testIsDrawn(BuildJourneyDrawing(journey, networks));
  journey.m_rides.clear();
  TEST(BuildJourneyDrawing(journey, networks) == JourneyDrawing{}, ());
  // Nothing but a place.
  journey.m_walks = {Walk({kStart, kStart})};
  TEST(BuildJourneyDrawing(journey, networks) == JourneyDrawing{}, ());
}

UNIT_TEST(JourneyDrawing_Equality)
{
  auto const load = [](uint32_t color, std::string const & name)
  {
    TimetableBuilder b;
    b.SetAgency("Test", "Etc/GMT-1");
    b.AddRoute({"1", "1", "Line 1", color});
    b.AddServiceDate(b.AddService("WK"), Date{2026, 12, 14});
    b.AddStop({"A", name, {43.60, 1.44}});
    b.AddStop({"B", "B", {43.61, 1.44}});
    b.AddStop({"C", "C", {43.62, 1.44}});
    AddLine(b, 0, {0, 1, 2});
    return std::vector{Load(std::move(b))};
  };
  Journey journey;
  journey.m_walks = {Walk({kStart, {43.60, 1.44}}), Walk({})};
  journey.m_rides = {Ride(0, 0, 2)};
  auto const drawing = BuildJourneyDrawing(journey, load(0xE2001A, "A"));

  // Another version of the timetable, and delays.
  auto late = journey;
  late.m_departureUtc += 60;
  late.m_rides[0].m_departureUtc += 60;
  late.m_rides[0].m_realtimeDeparture = true;
  TEST(BuildJourneyDrawing(late, load(0xE2001A, "A")) == drawing, ());

  TEST(BuildJourneyDrawing(journey, load(0x00963F, "A")) != drawing, ());
  TEST(BuildJourneyDrawing(journey, load(0xE2001A, "Z")) != drawing, ());
  auto shorter = journey;
  shorter.m_rides[0].m_alightPos = 1;
  TEST(BuildJourneyDrawing(shorter, load(0xE2001A, "A")) != drawing, ());
  auto otherWalk = journey;
  otherWalk.m_walks[0].m_path.insert(otherWalk.m_walks[0].m_path.begin() + 1, {43.5990, 1.4400});
  TEST(BuildJourneyDrawing(otherWalk, load(0xE2001A, "A")) != drawing, ());

  // The same points, but one goes on foot where the other rides.
  auto onFoot = journey;
  onFoot.m_walks[0].m_path.push_back({43.61, 1.44});
  onFoot.m_rides[0].m_boardPos = 1;
  auto const partOnFoot = BuildJourneyDrawing(onFoot, load(0xE2001A, "A"));
  TEST(partOnFoot.m_subroutes[0].m_polyline == drawing.m_subroutes[0].m_polyline, ());
  auto sameMarks = partOnFoot;
  sameMarks.m_marks = drawing.m_marks;
  sameMarks.m_subroutes[0].m_markers = drawing.m_subroutes[0].m_markers;
  TEST(sameMarks != drawing, ());
}

UNIT_TEST(JourneyDrawing_OfTheView)
{
  auto b = Lines();
  auto const first = AddLine(b, kMetro, {kStopA, kStopB});
  auto const second = AddLine(b, kBus, {kStopC, kStopD});

  TransitJourneys::View view;
  TEST(BuildJourneyDrawing(view) == JourneyDrawing{}, ());

  view.m_walkOnly = WalkRouter::Path{600, 800.0, {kStart, kFinish}};
  auto const onFoot = BuildJourneyDrawing(view);
  TEST_EQUAL(onFoot.m_subroutes.at(0).m_style.size(), 1, ());
  TestIsWalk(onFoot, 0);
  TestLine(onFoot, 0, {kStart, kFinish});
  TEST(onFoot.m_marks.empty(), ());

  view.m_networks = {Load(std::move(b))};
  view.m_journeys.resize(2);
  for (auto & shown : view.m_journeys)
    shown.m_journey.m_walks.resize(2);
  view.m_journeys[0].m_journey.m_rides = {Ride(first, 0, 1)};
  view.m_journeys[1].m_journey.m_rides = {Ride(second, 0, 1)};
  TestIsRide(BuildJourneyDrawing(view), 0, 0xE2001A);
  view.m_selected = 1;
  TestIsRide(BuildJourneyDrawing(view), 0, 0x00963F);
}
}  // namespace journey_display_tests

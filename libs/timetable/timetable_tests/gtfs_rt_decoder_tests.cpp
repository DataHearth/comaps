#include "testing/testing.hpp"

#include "timetable/gtfs_rt_decoder.hpp"
#include "timetable/timetable_tests_support/realtime_bytes.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace gtfs_rt_decoder_tests
{
using namespace timetable;
using tests_support::Field;
using tests_support::Varint;

// Field numbers of gtfs-realtime.proto.
uint32_t constexpr kMessageHeader = 1, kMessageEntity = 2;
uint32_t constexpr kHeaderVersion = 1, kHeaderTimestamp = 3;
uint32_t constexpr kEntityId = 1, kEntityIsDeleted = 2, kEntityTripUpdate = 3, kEntityVehicle = 4, kEntityAlert = 5;
uint32_t constexpr kUpdateTrip = 1, kUpdateStop = 2, kUpdateDelay = 5;
uint32_t constexpr kTripId = 1, kTripStartTime = 2, kTripStartDate = 3, kTripRelationship = 4, kTripRouteId = 5;
uint32_t constexpr kStopSequence = 1, kStopArrival = 2, kStopDeparture = 3, kStopId = 4, kStopRelationship = 5;
uint32_t constexpr kEventDelay = 1, kEventTime = 2;
uint32_t constexpr kAlertPeriod = 1, kAlertSelector = 5, kAlertHeader = 10, kAlertDescription = 11;
uint32_t constexpr kPeriodStart = 1, kPeriodEnd = 2;
uint32_t constexpr kSelectorAgency = 1, kSelectorRoute = 2, kSelectorRouteType = 3, kSelectorTrip = 4,
                   kSelectorStop = 5, kSelectorDirection = 6;
uint32_t constexpr kTranslation = 1, kTranslationText = 1, kTranslationLanguage = 2;

uint64_t constexpr kTripAdded = 1, kTripUnscheduled = 2, kTripCanceled = 3, kTripReplacement = 5, kTripDuplicated = 6,
                   kTripDeleted = 7, kTripNew = 8;
uint64_t constexpr kStopSkipped = 1, kStopNoData = 2;

uint32_t constexpr kUnknownField = 100;

std::string Header(uint64_t timestamp)
{
  return Field(kMessageHeader, Field(kHeaderVersion, "2.0") + Field(kHeaderTimestamp, timestamp));
}

std::string TripUpdateEntity(std::string_view tripUpdate)
{
  return Field(kMessageEntity, Field(kEntityId, "e") + Field(kEntityTripUpdate, tripUpdate));
}

std::string AlertEntity(std::string_view alert)
{
  return Field(kMessageEntity, Field(kEntityId, "a") + Field(kEntityAlert, alert));
}

std::string Translation(std::string_view text, std::string_view language)
{
  return Field(kTranslation, Field(kTranslationText, text) + Field(kTranslationLanguage, language));
}

std::string UnknownFieldsOfEveryWireType()
{
  return Field(kUnknownField, 7) + Varint(kUnknownField << 3 | 1) + std::string(8, '\xFF') +
         Field(kUnknownField, "ignored") + Varint(kUnknownField << 3 | 5) + std::string(4, '\xFF');
}

UNIT_TEST(GtfsRt_TripUpdate)
{
  auto const trip = Field(kTripId, "T1") + Field(kTripRouteId, "R1") + Field(kTripStartDate, "20261223") +
                    Field(kTripStartTime, "25:10:00");
  auto const first = Field(kStopId, "A") + Field(kStopDeparture, Field(kEventDelay, 120));
  auto const second = Field(kStopSequence, 5) + Field(kStopArrival, Field(kEventTime, 1798052000));

  auto const feed =
      DecodeGtfsRt(Header(1798051568) +
                   TripUpdateEntity(Field(kUpdateTrip, trip) + Field(kUpdateStop, first) + Field(kUpdateStop, second)));
  TEST(feed, ());
  TEST_EQUAL(feed->m_timestampUtc, 1798051568, ());
  TEST(feed->m_alerts.empty(), ());
  TEST_EQUAL(feed->m_trips.size(), 1, ());

  auto const & t = feed->m_trips[0];
  TEST_EQUAL(t.m_tripId, "T1", ());
  TEST_EQUAL(t.m_routeId, "R1", ());
  TEST(t.m_refs.empty(), ());
  TEST(t.m_startDate, ());
  TEST_EQUAL(*t.m_startDate, (Date{2026, 12, 23}), ());
  TEST(t.m_startSec, ());
  TEST_EQUAL(*t.m_startSec, 90600, ());
  TEST(!t.m_cancelled, ());
  TEST(!t.m_delaySec, ());
  TEST_EQUAL(t.m_stops.size(), 2, ());

  auto const & a = t.m_stops[0];
  TEST_EQUAL(a.m_stopId, "A", ());
  TEST(!a.m_stopSequence, ());
  TEST_EQUAL(a.m_aimedUtc, 0, ());
  TEST_EQUAL(a.m_expectedUtc, 0, ());
  TEST(a.m_delaySec, ());
  TEST_EQUAL(*a.m_delaySec, 120, ());
  TEST(!a.m_skipped, ());
  TEST(!a.m_noData, ());

  auto const & b = t.m_stops[1];
  TEST_EQUAL(b.m_stopId, "", ());
  TEST(b.m_stopSequence, ());
  TEST_EQUAL(*b.m_stopSequence, 5, ());
  TEST_EQUAL(b.m_expectedUtc, 1798052000, ());
  TEST(!b.m_delaySec, ());
}

UNIT_TEST(GtfsRt_DepartureBeforeArrival)
{
  auto const both = Field(kStopId, "A") + Field(kStopArrival, Field(kEventTime, 100) + Field(kEventDelay, 10)) +
                    Field(kStopDeparture, Field(kEventTime, 200) + Field(kEventDelay, 20));
  auto const emptyDeparture =
      Field(kStopId, "B") + Field(kStopArrival, Field(kEventTime, 300)) + Field(kStopDeparture, "");

  auto const feed =
      DecodeGtfsRt(Header(0) + TripUpdateEntity(Field(kUpdateTrip, Field(kTripId, "T1")) + Field(kUpdateStop, both) +
                                                Field(kUpdateStop, emptyDeparture)));
  TEST(feed, ());
  TEST_EQUAL(feed->m_timestampUtc, 0, ());
  TEST_EQUAL(feed->m_trips.size(), 1, ());
  auto const & stops = feed->m_trips[0].m_stops;
  TEST_EQUAL(stops.size(), 2, ());
  TEST_EQUAL(stops[0].m_expectedUtc, 200, ());
  TEST_EQUAL(*stops[0].m_delaySec, 20, ());
  TEST_EQUAL(stops[1].m_expectedUtc, 300, ());
  TEST(!stops[1].m_delaySec, ());
}

UNIT_TEST(GtfsRt_ArrivalApartFromDeparture)
{
  auto const both = Field(kStopId, "A") + Field(kStopArrival, Field(kEventTime, 1000) + Field(kEventDelay, 120)) +
                    Field(kStopDeparture, Field(kEventTime, 2000) + Field(kEventDelay, 300));
  auto const departureOnly =
      Field(kStopId, "B") + Field(kStopArrival, "") + Field(kStopDeparture, Field(kEventDelay, 300));
  auto const arrivalOnly = Field(kStopId, "C") + Field(kStopArrival, Field(kEventTime, 3000) + Field(kEventDelay, 0));

  auto const feed =
      DecodeGtfsRt(Header(0) + TripUpdateEntity(Field(kUpdateTrip, Field(kTripId, "T1")) + Field(kUpdateStop, both) +
                                                Field(kUpdateStop, departureOnly) + Field(kUpdateStop, arrivalOnly)));
  TEST(feed, ());
  TEST_EQUAL(feed->m_trips.size(), 1, ());
  auto const & stops = feed->m_trips[0].m_stops;
  TEST_EQUAL(stops.size(), 3, ());

  TEST_EQUAL(stops[0].m_expectedUtc, 2000, ());
  TEST_EQUAL(stops[0].m_delaySec, std::optional<int32_t>(300), ());
  TEST_EQUAL(stops[0].m_arrivalExpectedUtc, 1000, ());
  TEST_EQUAL(stops[0].m_arrivalDelaySec, std::optional<int32_t>(120), ());

  TEST_EQUAL(stops[1].m_delaySec, std::optional<int32_t>(300), ());
  TEST_EQUAL(stops[1].m_arrivalExpectedUtc, 0, ());
  TEST(!stops[1].m_arrivalDelaySec, ());

  TEST_EQUAL(stops[2].m_expectedUtc, 3000, ());
  TEST_EQUAL(stops[2].m_delaySec, std::optional<int32_t>(0), ());
  TEST_EQUAL(stops[2].m_arrivalExpectedUtc, 3000, ());
  TEST_EQUAL(stops[2].m_arrivalDelaySec, std::optional<int32_t>(0), ());

  for (auto const & stop : stops)
  {
    TEST_EQUAL(stop.m_arrivalAimedUtc, 0, (stop.m_stopId));
    TEST_EQUAL(stop.m_isArrivalOnly, stop.m_stopId == "C", (stop.m_stopId));
  }
}

UNIT_TEST(GtfsRt_NegativeDelay)
{
  auto const delay = Field(kEventDelay, static_cast<uint64_t>(int64_t{-60}));
  TEST_EQUAL(delay.size(), 11, ());

  auto const feed =
      DecodeGtfsRt(Header(0) + TripUpdateEntity(Field(kUpdateTrip, Field(kTripId, "T1")) +
                                                Field(kUpdateStop, Field(kStopId, "A") + Field(kStopDeparture, delay)) +
                                                Field(kUpdateDelay, static_cast<uint64_t>(int64_t{-30}))));
  TEST(feed, ());
  TEST_EQUAL(feed->m_trips.size(), 1, ());
  TEST_EQUAL(*feed->m_trips[0].m_stops[0].m_delaySec, -60, ());
  TEST_EQUAL(*feed->m_trips[0].m_delaySec, -30, ());
}

UNIT_TEST(GtfsRt_Relationships)
{
  auto const trip = [](std::string_view id, uint64_t relationship)
  { return TripUpdateEntity(Field(kUpdateTrip, Field(kTripId, id) + Field(kTripRelationship, relationship))); };
  auto const stops = Field(kUpdateStop, Field(kStopId, "A") + Field(kStopRelationship, kStopSkipped)) +
                     Field(kUpdateStop, Field(kStopId, "B") + Field(kStopRelationship, kStopNoData)) +
                     Field(kUpdateStop, Field(kStopId, "C") + Field(kStopRelationship, 0));

  auto const feed = DecodeGtfsRt(
      Header(0) + trip("canceled", kTripCanceled) + trip("added", kTripAdded) + trip("unscheduled", kTripUnscheduled) +
      trip("replacement", kTripReplacement) + trip("duplicated", kTripDuplicated) + trip("new", kTripNew) +
      trip("deleted", kTripDeleted) + TripUpdateEntity(Field(kUpdateTrip, Field(kTripId, "stops")) + stops) +
      TripUpdateEntity(Field(kUpdateTrip, Field(kTripId, "late")) + Field(kUpdateDelay, 90)) +
      TripUpdateEntity(Field(kUpdateTrip, Field(kTripRouteId, "R1")) + Field(kUpdateDelay, 30)) +
      Field(kMessageEntity, Field(kEntityId, "gone") + Field(kEntityIsDeleted, 1) +
                                Field(kEntityTripUpdate, Field(kUpdateTrip, Field(kTripId, "gone")))));
  TEST(feed, ());
  TEST_EQUAL(feed->m_trips.size(), 4, ());

  TEST_EQUAL(feed->m_trips[0].m_tripId, "canceled", ());
  TEST(feed->m_trips[0].m_cancelled, ());
  TEST(!feed->m_trips[0].m_deleted, ());
  TEST_EQUAL(feed->m_trips[1].m_tripId, "deleted", ());
  TEST(feed->m_trips[1].m_deleted, ());
  TEST(!feed->m_trips[1].m_cancelled, ());

  auto const & withStops = feed->m_trips[2];
  TEST_EQUAL(withStops.m_tripId, "stops", ());
  TEST(!withStops.m_cancelled, ());
  TEST_EQUAL(withStops.m_stops.size(), 3, ());
  TEST(withStops.m_stops[0].m_skipped, ());
  TEST(!withStops.m_stops[0].m_noData, ());
  TEST(!withStops.m_stops[1].m_skipped, ());
  TEST(withStops.m_stops[1].m_noData, ());
  TEST(!withStops.m_stops[2].m_skipped, ());
  TEST(!withStops.m_stops[2].m_noData, ());

  auto const & late = feed->m_trips[3];
  TEST_EQUAL(late.m_tripId, "late", ());
  TEST(late.m_stops.empty(), ());
  TEST(late.m_delaySec, ());
  TEST_EQUAL(*late.m_delaySec, 90, ());
}

UNIT_TEST(GtfsRt_Alert)
{
  auto const alert =
      Field(kAlertPeriod, Field(kPeriodStart, 1000) + Field(kPeriodEnd, 2000)) +
      Field(kAlertPeriod, Field(kPeriodStart, 3000)) + Field(kAlertSelector, Field(kSelectorStop, "S1")) +
      Field(kAlertSelector, Field(kSelectorRoute, "R1")) + Field(kAlertSelector, Field(kSelectorAgency, "AG")) +
      Field(kAlertSelector, Field(kSelectorTrip, Field(kTripId, "T9"))) +
      Field(kAlertSelector, Field(kSelectorRouteType, 3)) +
      Field(kAlertSelector, Field(kSelectorRoute, "R2") + Field(kSelectorStop, "S2") + Field(kSelectorDirection, 1)) +
      Field(kAlertSelector, Field(kSelectorDirection, 1)) +
      Field(kAlertHeader, Translation("Travaux", "fr") + Translation("Works", "en")) +
      Field(kAlertDescription,
            Translation("<p>Ligne&nbsp;B : trafic <b>interrompu</b></p>", "fr") + Translation("<p> </p>", "en"));

  auto const feed = DecodeGtfsRt(Header(1798051568) + AlertEntity(alert));
  TEST(feed, ());
  TEST(feed->m_trips.empty(), ());
  TEST_EQUAL(feed->m_alerts.size(), 1, ());
  auto const & a = feed->m_alerts[0];

  TEST_EQUAL(a.m_periods.size(), 2, ());
  TEST_EQUAL(a.m_periods[0], (std::pair<int64_t, int64_t>(1000, 2000)), ());
  TEST_EQUAL(a.m_periods[1], (std::pair<int64_t, int64_t>(3000, 0)), ());

  TEST_EQUAL(a.m_selectors.size(), 6, ());
  auto const isEmpty = [](RtSelector const & s)
  { return s.m_routeId.empty() && s.m_stopId.empty() && s.m_tripRefs.empty() && s.m_routeType == -1; };
  TEST_EQUAL(a.m_selectors[0].m_stopId, "S1", ());
  TEST(a.m_selectors[0].m_routeId.empty(), ());
  TEST_EQUAL(a.m_selectors[1].m_routeId, "R1", ());
  TEST(a.m_selectors[1].m_stopId.empty(), ());
  TEST(isEmpty(a.m_selectors[2]), ());
  TEST_EQUAL(a.m_selectors[3].m_tripRefs, std::vector<std::string>{"T9"}, ());
  TEST(a.m_selectors[3].m_routeId.empty(), ());
  TEST_EQUAL(a.m_selectors[4].m_routeType, 3, ());
  TEST(a.m_selectors[4].m_routeId.empty(), ());
  TEST_EQUAL(a.m_selectors[5].m_routeId, "R2", ());
  TEST_EQUAL(a.m_selectors[5].m_stopId, "S2", ());

  TEST_EQUAL(a.m_title.size(), 2, ());
  TEST_EQUAL(a.m_title[0].m_lang, "fr", ());
  TEST_EQUAL(a.m_title[0].m_text, "Travaux", ());
  TEST_EQUAL(a.m_title[1].m_lang, "en", ());
  TEST_EQUAL(a.m_title[1].m_text, "Works", ());
  TEST_EQUAL(a.m_text.size(), 1, ());
  TEST_EQUAL(a.m_text[0].m_lang, "fr", ());
  TEST_EQUAL(a.m_text[0].m_text, "Ligne B : trafic interrompu", ());
}

UNIT_TEST(GtfsRt_AlertSelectorOnRouteOfTrip)
{
  auto const feed = DecodeGtfsRt(
      Header(0) + AlertEntity(Field(kAlertSelector, Field(kSelectorTrip, Field(kTripRouteId, "R7") +
                                                                             Field(kTripStartTime, "08:00:00"))) +
                              Field(kAlertHeader, Translation("Travaux", ""))));
  TEST(feed, ());
  TEST_EQUAL(feed->m_alerts.size(), 1, ());
  TEST(feed->m_alerts[0].m_periods.empty(), ());
  TEST_EQUAL(feed->m_alerts[0].m_selectors.size(), 1, ());
  TEST_EQUAL(feed->m_alerts[0].m_selectors[0].m_routeId, "R7", ());
  TEST(feed->m_alerts[0].m_selectors[0].m_tripRefs.empty(), ());
  TEST_EQUAL(feed->m_alerts[0].m_title[0].m_lang, "", ());
}

// An alert that reaches nothing the app can tell apart must not be widened to the whole network.
UNIT_TEST(GtfsRt_AlertNotDisplayable)
{
  auto const title = Field(kAlertHeader, Translation("Travaux", "fr"));
  auto const feed = DecodeGtfsRt(
      Header(0) + AlertEntity(Field(kAlertSelector, Field(kSelectorDirection, 1)) + title) +
      AlertEntity(Field(kAlertSelector, Field(kSelectorTrip, Field(kTripStartTime, "08:00:00"))) + title) +
      AlertEntity(Field(kAlertSelector, "") + title) + AlertEntity(title) +
      AlertEntity(Field(kAlertSelector, Field(kSelectorStop, "S1")) + Field(kAlertHeader, Translation("<br>", "fr"))) +
      AlertEntity(Field(kAlertSelector, Field(kSelectorStop, "S1"))));
  TEST(feed, ());
  TEST(feed->m_alerts.empty(), ());
}

UNIT_TEST(GtfsRt_IgnoresVehiclesAndUnknownFields)
{
  auto const unknown = UnknownFieldsOfEveryWireType();
  auto const vehicle =
      Field(kMessageEntity, Field(kEntityId, "v") + Field(kEntityVehicle, Field(1, Field(kTripId, "V1")) + unknown));
  auto const stop = Field(kStopId, "A") + unknown + Field(kStopDeparture, unknown + Field(kEventDelay, 60));
  auto const tripUpdate = unknown + Field(kUpdateTrip, unknown + Field(kTripId, "T1")) + Field(kUpdateStop, stop);
  auto const alert = unknown + Field(kAlertSelector, unknown + Field(kSelectorStop, "S1")) +
                     Field(kAlertPeriod, unknown + Field(kPeriodEnd, 2000)) +
                     Field(kAlertHeader, unknown + Field(kTranslation, unknown + Field(kTranslationText, "Travaux")));

  auto const feed = DecodeGtfsRt(unknown + Field(kMessageHeader, unknown + Field(kHeaderTimestamp, 1798051568)) +
                                 vehicle + Field(kMessageEntity, unknown + Field(kEntityTripUpdate, tripUpdate)) +
                                 unknown + AlertEntity(alert) + unknown);
  TEST(feed, ());
  TEST_EQUAL(feed->m_timestampUtc, 1798051568, ());
  TEST_EQUAL(feed->m_trips.size(), 1, ());
  TEST_EQUAL(feed->m_trips[0].m_tripId, "T1", ());
  TEST_EQUAL(feed->m_trips[0].m_stops.size(), 1, ());
  TEST_EQUAL(feed->m_trips[0].m_stops[0].m_stopId, "A", ());
  TEST_EQUAL(*feed->m_trips[0].m_stops[0].m_delaySec, 60, ());
  TEST_EQUAL(feed->m_alerts.size(), 1, ());
  TEST_EQUAL(feed->m_alerts[0].m_selectors[0].m_stopId, "S1", ());
  TEST_EQUAL(feed->m_alerts[0].m_periods[0], (std::pair<int64_t, int64_t>(0, 2000)), ());
  TEST_EQUAL(feed->m_alerts[0].m_title[0].m_text, "Travaux", ());
}

UNIT_TEST(GtfsRt_Unreadable)
{
  TEST(!DecodeGtfsRt("<html><body>503</body></html>"), ());
  TEST(!DecodeGtfsRt(R"({"error": "unauthorized"})"), ());
  TEST(!DecodeGtfsRt("Service Unavailable"), ());

  auto const stop = Field(kStopId, std::string(200, 'S')) + Field(kStopDeparture, Field(kEventTime, 1798052000));
  auto const valid =
      Header(1798051568) + TripUpdateEntity(Field(kUpdateTrip, Field(kTripId, "T1")) + Field(kUpdateStop, stop));
  TEST(DecodeGtfsRt(valid), ());

  // Every cut that does not fall between two top-level fields leaves a varint or a length short.
  auto const headerSize = Header(1798051568).size();
  for (size_t size = 1; size < valid.size(); ++size)
    if (size != headerSize)
      TEST(!DecodeGtfsRt(std::string_view(valid).substr(0, size)), (size));

  // The entity is long enough for a two-byte length: this cut is in the middle of that varint.
  TEST_EQUAL(static_cast<uint8_t>(valid[headerSize + 1]) & 0x80, 0x80, ());
  TEST(!DecodeGtfsRt(std::string_view(valid).substr(0, headerSize + 2)), ());

  TEST(!DecodeGtfsRt(Header(1798051568) + Varint(kMessageEntity << 3 | 2) + Varint(1000) + "short"), ());
  TEST(!DecodeGtfsRt(Varint(kMessageEntity << 3 | 2) + Varint(0xFFFFFFFFFFFFFFFFULL)), ());

  // The outer lengths hold; the varint of the timestamp and the length of the trip do not.
  TEST(!DecodeGtfsRt(Field(kMessageHeader, Varint(kHeaderTimestamp << 3) + "\x80")), ());
  TEST(!DecodeGtfsRt(TripUpdateEntity(Varint(kUpdateTrip << 3 | 2) + Varint(50) + "short")), ());

  TEST(!DecodeGtfsRt(Varint(kUnknownField << 3) + std::string(10, '\x80') + '\x01'), ());
  TEST(!DecodeGtfsRt(Varint(kUnknownField << 3 | 1) + "1234567"), ());
  TEST(!DecodeGtfsRt(Varint(kUnknownField << 3 | 5) + "123"), ());
  TEST(!DecodeGtfsRt(Varint(kUnknownField << 3 | 3)), ());
  TEST(!DecodeGtfsRt(Varint(kUnknownField << 3 | 4)), ());
  TEST(!DecodeGtfsRt(Field(0, 1)), ());

  // A known field in another encoding is not this format.
  TEST(!DecodeGtfsRt(Field(kMessageHeader, 5)), ());
  TEST(!DecodeGtfsRt(TripUpdateEntity(Field(kUpdateTrip, Field(kTripId, 5)))), ());
}

UNIT_TEST(GtfsRt_HeaderIsRequired)
{
  TEST(!DecodeGtfsRt(""), ());
  TEST(!DecodeGtfsRt(TripUpdateEntity(Field(kUpdateTrip, Field(kTripId, "T1")))), ());
  TEST(!DecodeGtfsRt(Field(kUnknownField, "not a feed")), ());

  auto const nothingToReport = DecodeGtfsRt(Header(1798051568));
  TEST(nothingToReport, ());
  TEST_EQUAL(nothingToReport->m_timestampUtc, 1798051568, ());
  TEST(nothingToReport->m_trips.empty(), ());
  TEST(nothingToReport->m_alerts.empty(), ());
}
}  // namespace gtfs_rt_decoder_tests

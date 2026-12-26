#include "testing/testing.hpp"

#include "timetable/siri_decoder.hpp"
#include "timetable/timetable_tests_support/realtime_bytes.hpp"

#include "platform/platform.hpp"

#include "coding/file_writer.hpp"

#include "base/file_name_utils.hpp"
#include "base/scope_guard.hpp"

#include <cstdint>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace siri_decoder_tests
{
using namespace timetable;

// 2026-12-23T00:00:00Z.
int64_t constexpr kMidnightUtc = 1797984000;

int64_t constexpr Utc(int hours, int minutes, int seconds = 0)
{
  return kMidnightUtc + hours * 3600 + minutes * 60 + seconds;
}

std::string const kJourney = R"(<EstimatedVehicleJourney>
  <RecordedAtTime>2026-12-23T18:13:15Z</RecordedAtTime>
  <LineRef>FR:Line::abc:</LineRef>
  <DirectionRef>OUTBOUND</DirectionRef>
  <FramedVehicleJourneyRef>
    <DataFrameRef>2026-12-23</DataFrameRef>
    <DatedVehicleJourneyRef>FR:VehicleJourney::8494:LOC</DatedVehicleJourneyRef>
  </FramedVehicleJourneyRef>
  <PublishedLineName>K20</PublishedLineName>
  <OriginName>Saint-Quentin</OriginName>
  <DestinationName>Toulouse Matabiau</DestinationName>
  <VehicleJourneyRef>FR:VehicleJourney::8494:LOC</VehicleJourneyRef>
  <TrainNumbers><TrainNumberRef>849418</TrainNumberRef></TrainNumbers>
  <RecordedCalls>
    <RecordedCall>
      <StopPointRef>FR:ScheduledStopPoint::87296004</StopPointRef>
      <Order>1</Order>
      <AimedDepartureTime>2026-12-23T19:18:00+01:00</AimedDepartureTime>
      <ExpectedDepartureTime>2026-12-23T19:18:30+01:00</ExpectedDepartureTime>
    </RecordedCall>
  </RecordedCalls>
  <EstimatedCalls>
    <EstimatedCall>
      <StopPointRef>FR:ScheduledStopPoint::87611004</StopPointRef>
      <Order>2</Order>
      <AimedArrivalTime>2026-12-23T20:03:00+01:00</AimedArrivalTime>
      <ExpectedArrivalTime>2026-12-23T20:07:00+01:00</ExpectedArrivalTime>
      <AimedDepartureTime>2026-12-23T20:04:00+01:00</AimedDepartureTime>
      <ExpectedDepartureTime>2026-12-23T20:09:00+01:00</ExpectedDepartureTime>
    </EstimatedCall>
  </EstimatedCalls>
</EstimatedVehicleJourney>)";

std::string XmlDocument(std::string const & journeys)
{
  return R"(<?xml version="1.0" encoding="UTF-8" standalone="yes"?>
<Siri xmlns="http://www.siri.org.uk/siri" version="2.0"><ServiceDelivery>
<ResponseTimestamp>2026-12-23T18:44:53.422Z</ResponseTimestamp>
<ProducerRef>HAFASRTH_ETlite</ProducerRef>
<EstimatedTimetableDelivery version="2.0">
<ResponseTimestamp>2026-12-23T18:44:53.422Z</ResponseTimestamp>
<EstimatedJourneyVersionFrame>
<RecordedAtTime>2026-12-23T18:44:53.422Z</RecordedAtTime>
)" + journeys +
         "</EstimatedJourneyVersionFrame></EstimatedTimetableDelivery></ServiceDelivery></Siri>\n";
}

// A journey of line L1 with one call, whose body is |call|.
std::string JourneyWithCall(std::string const & journeyFields, std::string const & call)
{
  return "<EstimatedVehicleJourney><LineRef>L1</LineRef><DatedVehicleJourneyRef>T1</DatedVehicleJourneyRef>" +
         journeyFields + "<EstimatedCalls><EstimatedCall><StopPointRef>S1</StopPointRef>" + call +
         "</EstimatedCall></EstimatedCalls></EstimatedVehicleJourney>";
}

std::string WithPrefix(std::string_view xml, std::string_view prefix)
{
  std::string res;
  for (size_t i = 0; i < xml.size(); ++i)
  {
    res += xml[i];
    if (xml[i] != '<' || i + 1 == xml.size() || xml[i + 1] == '?')
      continue;
    if (xml[i + 1] == '/')
      res += xml[++i];
    res += prefix;
    res += ':';
  }
  std::string const defaultNamespace = "xmlns=";
  size_t const pos = res.find(defaultNamespace);
  TEST(pos != std::string::npos, ());
  res.replace(pos, defaultNamespace.size(), "xmlns:" + std::string(prefix) + "=");
  return res;
}

std::string Describe(RtFeed const & feed)
{
  std::ostringstream out;
  out << feed.m_timestampUtc << '\n';
  for (auto const & trip : feed.m_trips)
  {
    out << trip.m_tripId << '|';
    for (auto const & ref : trip.m_refs)
      out << ref << ',';
    out << '|' << trip.m_routeId << '|' << trip.m_lineName << '|' << trip.m_destination << '|'
        << (trip.m_startDate ? DebugPrint(*trip.m_startDate) : "-") << '|' << trip.m_cancelled << '\n';
    for (auto const & stop : trip.m_stops)
      out << "  " << stop.m_stopId << '|' << stop.m_aimedUtc << '|' << stop.m_expectedUtc << '|' << stop.m_skipped
          << '\n';
  }
  out << feed.m_alerts.size() << '\n';
  return out.str();
}

void CheckReferenceJourney(RtFeed const & feed)
{
  TEST_EQUAL(feed.m_timestampUtc, 1798051493, ());
  TEST(feed.m_alerts.empty(), ());
  TEST_EQUAL(feed.m_trips.size(), 1, ());

  auto const & trip = feed.m_trips[0];
  TEST_EQUAL(trip.m_tripId, "FR:VehicleJourney::8494:LOC", ());
  TEST_EQUAL(trip.m_refs, std::vector<std::string>{"849418"}, ());
  TEST_EQUAL(trip.m_routeId, "FR:Line::abc:", ());
  TEST_EQUAL(trip.m_lineName, "K20", ());
  TEST_EQUAL(trip.m_destination, "Toulouse Matabiau", ());
  TEST(trip.m_startDate, ());
  TEST_EQUAL(*trip.m_startDate, (Date{2026, 12, 23}), ());
  TEST(!trip.m_startSec, ());
  TEST(!trip.m_cancelled, ());
  TEST(!trip.m_delaySec, ());

  TEST_EQUAL(trip.m_stops.size(), 2, ());
  auto const & recorded = trip.m_stops[0];
  TEST_EQUAL(recorded.m_stopId, "FR:ScheduledStopPoint::87296004", ());
  TEST_EQUAL(recorded.m_aimedUtc, Utc(18, 18), ());
  TEST_EQUAL(recorded.m_expectedUtc, Utc(18, 18, 30), ());

  auto const & estimated = trip.m_stops[1];
  TEST_EQUAL(estimated.m_stopId, "FR:ScheduledStopPoint::87611004", ());
  TEST_EQUAL(estimated.m_aimedUtc, Utc(19, 4), ());
  TEST_EQUAL(estimated.m_expectedUtc, Utc(19, 9), ());
  TEST(!estimated.m_stopSequence, ());
  TEST(!estimated.m_delaySec, ());
  TEST(!estimated.m_skipped, ());
  TEST(!estimated.m_noData, ());
}

RtStopUpdate OnlyStop(std::string const & journeyFields, std::string const & call)
{
  auto const feed = DecodeSiri(XmlDocument(JourneyWithCall(journeyFields, call)));
  TEST(feed, (call));
  TEST_EQUAL(feed->m_trips.size(), 1, (call));
  TEST_EQUAL(feed->m_trips[0].m_stops.size(), 1, (call));
  return feed->m_trips[0].m_stops[0];
}

std::string WriteTmpFile(std::string const & name, std::string const & contents)
{
  std::string const path = GetPlatform().TmpPathForFile(name);
  FileWriter(path).Write(contents.data(), contents.size());
  return path;
}

UNIT_TEST(Siri_EstimatedTimetableXml)
{
  auto const feed = DecodeSiri(XmlDocument(kJourney));
  TEST(feed, ());
  CheckReferenceJourney(*feed);
}

UNIT_TEST(Siri_TerminusUsesArrival)
{
  auto const stop = OnlyStop("",
                             "<AimedArrivalTime>2026-12-23T20:03:00+01:00</AimedArrivalTime>"
                             "<ExpectedArrivalTime>2026-12-23T20:07:00+01:00</ExpectedArrivalTime>");
  TEST_EQUAL(stop.m_aimedUtc, Utc(19, 3), ());
  TEST_EQUAL(stop.m_expectedUtc, Utc(19, 7), ());
}

UNIT_TEST(Siri_DepartureIsNotMixedWithArrival)
{
  auto const stop = OnlyStop("",
                             "<AimedArrivalTime>2026-12-23T20:03:00+01:00</AimedArrivalTime>"
                             "<ExpectedArrivalTime>2026-12-23T20:01:00+01:00</ExpectedArrivalTime>"
                             "<AimedDepartureTime>2026-12-23T20:04:00+01:00</AimedDepartureTime>");
  TEST_EQUAL(stop.m_aimedUtc, Utc(19, 4), ());
  TEST_EQUAL(stop.m_expectedUtc, 0, ());
}

UNIT_TEST(Siri_ArrivalApartFromDeparture)
{
  auto const both = OnlyStop("",
                             "<AimedArrivalTime>2026-12-23T20:03:00+01:00</AimedArrivalTime>"
                             "<ExpectedArrivalTime>2026-12-23T20:05:00+01:00</ExpectedArrivalTime>"
                             "<AimedDepartureTime>2026-12-23T20:04:00+01:00</AimedDepartureTime>"
                             "<ExpectedDepartureTime>2026-12-23T20:09:00+01:00</ExpectedDepartureTime>");
  TEST_EQUAL(both.m_aimedUtc, Utc(19, 4), ());
  TEST_EQUAL(both.m_expectedUtc, Utc(19, 9), ());
  TEST_EQUAL(both.m_arrivalAimedUtc, Utc(19, 3), ());
  TEST_EQUAL(both.m_arrivalExpectedUtc, Utc(19, 5), ());
  TEST(!both.m_arrivalDelaySec, ());

  auto const actual = OnlyStop("",
                               "<AimedArrivalTime>2026-12-23T20:03:00+01:00</AimedArrivalTime>"
                               "<ExpectedArrivalTime>2026-12-23T20:05:00+01:00</ExpectedArrivalTime>"
                               "<ActualArrivalTime>2026-12-23T20:06:00+01:00</ActualArrivalTime>"
                               "<AimedDepartureTime>2026-12-23T20:04:00+01:00</AimedDepartureTime>");
  TEST_EQUAL(actual.m_arrivalExpectedUtc, Utc(19, 6), ());

  auto const departureOnly = OnlyStop("",
                                      "<AimedDepartureTime>2026-12-23T20:04:00+01:00</AimedDepartureTime>"
                                      "<ExpectedDepartureTime>2026-12-23T20:09:00+01:00</ExpectedDepartureTime>");
  TEST_EQUAL(departureOnly.m_arrivalAimedUtc, 0, ());
  TEST_EQUAL(departureOnly.m_arrivalExpectedUtc, 0, ());

  auto const arrivalOnly = OnlyStop("",
                                    "<AimedArrivalTime>2026-12-23T20:03:00+01:00</AimedArrivalTime>"
                                    "<ExpectedArrivalTime>2026-12-23T20:07:00+01:00</ExpectedArrivalTime>");
  TEST_EQUAL(arrivalOnly.m_aimedUtc, Utc(19, 3), ());
  TEST_EQUAL(arrivalOnly.m_expectedUtc, Utc(19, 7), ());
  TEST_EQUAL(arrivalOnly.m_arrivalAimedUtc, Utc(19, 3), ());
  TEST_EQUAL(arrivalOnly.m_arrivalExpectedUtc, Utc(19, 7), ());

  TEST(arrivalOnly.m_isArrivalOnly, ());
  for (auto const & stop : {both, actual, departureOnly})
    TEST(!stop.m_isArrivalOnly, ());
}

UNIT_TEST(Siri_JsonArrivalApartFromDeparture)
{
  auto const feed = DecodeSiri(R"({"estimatedJourneyVersionFrame": [{"estimatedVehicleJourney": [{
    "datedVehicleJourneyRef": {"value": "T1"},
    "estimatedCalls": {"estimatedCall": [
      {"stopPointRef": {"value": "S1"},
       "aimedArrivalTime": "2026-12-23T19:03:00Z", "expectedArrivalTime": "2026-12-23T19:05:00Z",
       "aimedDepartureTime": "2026-12-23T19:04:00Z", "expectedDepartureTime": "2026-12-23T19:09:00Z"}
    ]}}]}]})");
  TEST(feed, ());
  TEST_EQUAL(feed->m_trips.size(), 1, ());
  TEST_EQUAL(feed->m_trips[0].m_stops.size(), 1, ());
  auto const & stop = feed->m_trips[0].m_stops[0];
  TEST_EQUAL(stop.m_aimedUtc, Utc(19, 4), ());
  TEST_EQUAL(stop.m_expectedUtc, Utc(19, 9), ());
  TEST_EQUAL(stop.m_arrivalAimedUtc, Utc(19, 3), ());
  TEST_EQUAL(stop.m_arrivalExpectedUtc, Utc(19, 5), ());
}

UNIT_TEST(Siri_NoExpectedTime)
{
  auto const aimedOnly = OnlyStop("", "<AimedDepartureTime>2026-12-23T20:04:00+01:00</AimedDepartureTime>");
  TEST_EQUAL(aimedOnly.m_aimedUtc, Utc(19, 4), ());
  TEST_EQUAL(aimedOnly.m_expectedUtc, 0, ());

  auto const actualOnly = OnlyStop("",
                                   "<AimedDepartureTime>2026-12-23T20:04:00+01:00</AimedDepartureTime>"
                                   "<ActualDepartureTime>2026-12-23T20:06:00+01:00</ActualDepartureTime>");
  TEST_EQUAL(actualOnly.m_aimedUtc, Utc(19, 4), ());
  TEST_EQUAL(actualOnly.m_expectedUtc, Utc(19, 6), ());

  auto const unreadableTime = OnlyStop("",
                                       "<AimedDepartureTime>2026-12-23T20:04:00+01:00</AimedDepartureTime>"
                                       "<ExpectedDepartureTime>soon</ExpectedDepartureTime>");
  TEST_EQUAL(unreadableTime.m_aimedUtc, Utc(19, 4), ());
  TEST_EQUAL(unreadableTime.m_expectedUtc, 0, ());
}

UNIT_TEST(Siri_Cancellation)
{
  std::string const times = "<AimedDepartureTime>2026-12-23T20:04:00+01:00</AimedDepartureTime>";

  auto const journey = DecodeSiri(XmlDocument(JourneyWithCall("<Cancellation>true</Cancellation>", times)));
  TEST(journey, ());
  TEST_EQUAL(journey->m_trips.size(), 1, ());
  TEST(journey->m_trips[0].m_cancelled, ());
  TEST(!journey->m_trips[0].m_stops[0].m_skipped, ());

  auto const call = DecodeSiri(XmlDocument(JourneyWithCall("", times + "<Cancellation>true</Cancellation>")));
  TEST(call, ());
  TEST_EQUAL(call->m_trips.size(), 1, ());
  TEST(!call->m_trips[0].m_cancelled, ());
  TEST(call->m_trips[0].m_stops[0].m_skipped, ());

  auto const neither = DecodeSiri(
      XmlDocument(JourneyWithCall("<Cancellation>false</Cancellation>", times + "<Cancellation>false</Cancellation>")));
  TEST(neither, ());
  TEST(!neither->m_trips[0].m_cancelled, ());
  TEST(!neither->m_trips[0].m_stops[0].m_skipped, ());
}

UNIT_TEST(Siri_SkipsExtraJourneys)
{
  std::string const times = "<AimedDepartureTime>2026-12-23T20:04:00+01:00</AimedDepartureTime>";
  auto const feed = DecodeSiri(XmlDocument(JourneyWithCall("<ExtraJourney>true</ExtraJourney>", times) + kJourney +
                                           JourneyWithCall("<ExtraJourney>false</ExtraJourney>", times)));
  TEST(feed, ());
  TEST_EQUAL(feed->m_trips.size(), 2, ());
  TEST_EQUAL(feed->m_trips[0].m_tripId, "FR:VehicleJourney::8494:LOC", ());
  TEST_EQUAL(feed->m_trips[1].m_tripId, "T1", ());
}

UNIT_TEST(Siri_JourneyReferences)
{
  auto const withoutDated =
      DecodeSiri(XmlDocument("<EstimatedVehicleJourney><VehicleJourneyRef>V1</VehicleJourneyRef>"
                             "<TrainNumbers><TrainNumberRef>12</TrainNumberRef><TrainNumberRef>12</TrainNumberRef>"
                             "<TrainNumberRef>V1</TrainNumberRef><TrainNumberRef>13</TrainNumberRef></TrainNumbers>"
                             "</EstimatedVehicleJourney>"));
  TEST(withoutDated, ());
  TEST_EQUAL(withoutDated->m_trips.size(), 1, ());
  TEST_EQUAL(withoutDated->m_trips[0].m_tripId, "V1", ());
  TEST_EQUAL(withoutDated->m_trips[0].m_refs, (std::vector<std::string>{"12", "13"}), ());
  TEST(!withoutDated->m_trips[0].m_startDate, ());

  auto const both =
      DecodeSiri(XmlDocument("<EstimatedVehicleJourney><FramedVehicleJourneyRef><DataFrameRef>any</DataFrameRef>"
                             "<DatedVehicleJourneyRef>D1</DatedVehicleJourneyRef></FramedVehicleJourneyRef>"
                             "<VehicleJourneyRef>V1</VehicleJourneyRef></EstimatedVehicleJourney>"));
  TEST(both, ());
  TEST_EQUAL(both->m_trips.size(), 1, ());
  TEST_EQUAL(both->m_trips[0].m_tripId, "D1", ());
  TEST_EQUAL(both->m_trips[0].m_refs, std::vector<std::string>{"V1"}, ());
  TEST(!both->m_trips[0].m_startDate, ());

  auto const anonymous =
      DecodeSiri(XmlDocument("<EstimatedVehicleJourney><LineRef>L1</LineRef></EstimatedVehicleJourney>"));
  TEST(anonymous, ());
  TEST(anonymous->m_trips.empty(), ());
}

UNIT_TEST(Siri_PrefixedXml)
{
  std::string const prefixed = WithPrefix(XmlDocument(kJourney), "siri");
  TEST(prefixed.find("<siri:EstimatedVehicleJourney>") != std::string::npos, ());
  TEST(prefixed.find("</siri:Siri>") != std::string::npos, ());

  auto const feed = DecodeSiri(prefixed);
  TEST(feed, ());
  CheckReferenceJourney(*feed);
}

UNIT_TEST(Siri_JsonCamelCaseWithoutWrapper)
{
  auto const feed = DecodeSiri(R"({
    "responseTimestamp": "2026-12-23T18:44:53.720922899Z",
    "status": true,
    "estimatedJourneyVersionFrame": [{
      "recordedAtTime": "2026-12-23T18:44:53.720922899Z",
      "estimatedVehicleJourney": [{
        "lineRef": {"value": "85001:2026-12-23"},
        "datedVehicleJourneyRef": {"value": "85001:2026-12-23"},
        "cancellation": true,
        "publishedLineName": [{"value": "85001"}],
        "destinationName": [{"value": "Chamonix", "lang": "FRA"}, {"value": "Chamonix Bus Station", "lang": "ENG"}],
        "estimatedCalls": {"estimatedCall": []},
        "recordedCalls": {"recordedCall": [
          {"stopPointRef": {"value": "XYL"}, "order": 1,
           "stopPointName": [{"value": "Lyon - Gerland Bus Station", "lang": "ENG"}],
           "extraCall": false, "cancellation": false,
           "aimedDepartureTime": "2026-12-23T06:00:00Z", "actualDepartureTime": "2026-12-23T06:17:27Z"},
          {"stopPointRef": {"value": "CMX"}, "order": 4, "cancellation": true,
           "aimedArrivalTime": "2026-12-23T09:20:00Z", "actualArrivalTime": "2026-12-23T09:23:38Z"}
        ]},
        "isCompleteStopSequence": true
      }]
    }]
  })");
  TEST(feed, ());
  TEST_EQUAL(feed->m_timestampUtc, 1798051493, ());
  TEST_EQUAL(feed->m_trips.size(), 1, ());

  auto const & trip = feed->m_trips[0];
  TEST_EQUAL(trip.m_tripId, "85001:2026-12-23", ());
  TEST(trip.m_refs.empty(), ());
  TEST_EQUAL(trip.m_routeId, "85001:2026-12-23", ());
  TEST_EQUAL(trip.m_lineName, "85001", ());
  TEST_EQUAL(trip.m_destination, "Chamonix", ());
  TEST(!trip.m_startDate, ());
  TEST(trip.m_cancelled, ());

  TEST_EQUAL(trip.m_stops.size(), 2, ());
  TEST_EQUAL(trip.m_stops[0].m_stopId, "XYL", ());
  TEST_EQUAL(trip.m_stops[0].m_aimedUtc, Utc(6, 0), ());
  TEST_EQUAL(trip.m_stops[0].m_expectedUtc, Utc(6, 17, 27), ());
  TEST(!trip.m_stops[0].m_skipped, ());
  TEST_EQUAL(trip.m_stops[1].m_stopId, "CMX", ());
  TEST_EQUAL(trip.m_stops[1].m_aimedUtc, Utc(9, 20), ());
  TEST_EQUAL(trip.m_stops[1].m_expectedUtc, Utc(9, 23, 38), ());
  TEST(trip.m_stops[1].m_skipped, ());
}

UNIT_TEST(Siri_JsonPascalCaseWithWrapper)
{
  auto const feed = DecodeSiri(R"({"Siri": {"ServiceDelivery": {
    "ResponseTimestamp": "2026-12-23T18:44:53Z",
    "Version": "2.0",
    "ProducerRef": "bordeaux",
    "EstimatedTimetableDelivery": [{
      "ResponseTimestamp": "2026-12-23T18:44:53Z",
      "Version": "2.0",
      "Status": false,
      "EstimatedJourneyVersionFrame": [{
        "EstimatedVehicleJourney": [{
          "LineRef": {"value": "bordeaux:Line:01:LOC"},
          "DirectionRef": {"value": "0"},
          "VehicleJourneyRef": {"value": "bordeaux:ServiceJourney:b_268435555_23:LOC"},
          "ExtraJourney": false,
          "Cancellation": false,
          "DestinationRef": {"value": "bordeaux:StopPoint:BP:2239:LOC"},
          "Monitored": true,
          "EstimatedCalls": {"EstimatedCall": [
            {"StopPointRef": {"value": "bordeaux:StopPoint:BP:9829:LOC"},
             "StopPointName": [{"value": "Blancherie", "lang": "fr"}],
             "AimedArrivalTime": "2026-12-23T18:07:00Z", "ExpectedArrivalTime": "2026-12-23T18:04:29Z",
             "AimedDepartureTime": "2026-12-23T18:07:00Z", "ExpectedDepartureTime": "2026-12-23T18:08:10Z"}
          ]}
        }]
      }]
    }]
  }}})");
  TEST(feed, ());
  TEST_EQUAL(feed->m_timestampUtc, 1798051493, ());
  TEST_EQUAL(feed->m_trips.size(), 1, ());

  auto const & trip = feed->m_trips[0];
  TEST_EQUAL(trip.m_tripId, "bordeaux:ServiceJourney:b_268435555_23:LOC", ());
  TEST(trip.m_refs.empty(), ());
  TEST_EQUAL(trip.m_routeId, "bordeaux:Line:01:LOC", ());
  TEST(!trip.m_cancelled, ());
  TEST_EQUAL(trip.m_stops.size(), 1, ());
  TEST_EQUAL(trip.m_stops[0].m_stopId, "bordeaux:StopPoint:BP:9829:LOC", ());
  TEST_EQUAL(trip.m_stops[0].m_aimedUtc, Utc(18, 7), ());
  TEST_EQUAL(trip.m_stops[0].m_expectedUtc, Utc(18, 8, 10), ());
  TEST(!trip.m_stops[0].m_skipped, ());
}

UNIT_TEST(Siri_LeadingBlanks)
{
  auto const xml = DecodeSiri("\xEF\xBB\xBF \r\n\t" + XmlDocument(kJourney));
  TEST(xml, ());
  CheckReferenceJourney(*xml);

  auto const json = DecodeSiri(" \n{\"estimatedJourneyVersionFrame\": []}");
  TEST(json, ());
  TEST(json->m_trips.empty(), ());
}

UNIT_TEST(Siri_Unreadable)
{
  std::string const valid = XmlDocument(kJourney + JourneyWithCall("", ""));

  TEST(!DecodeSiri(std::string_view(valid).substr(0, valid.size() / 2)), ());
  size_t const afterFirstJourney = valid.find("</EstimatedVehicleJourney>") + 30;
  TEST_LESS(afterFirstJourney, valid.size(), ());
  TEST(!DecodeSiri(std::string_view(valid).substr(0, afterFirstJourney)), ());
  TEST(!DecodeSiri(std::string_view(valid).substr(0, valid.size() - 9)), ());

  TEST(!DecodeSiri("<html><body>Service unavailable"), ());
  TEST(!DecodeSiri("<html><body><p>Service unavailable</p></body></html>"), ());
  TEST(!DecodeSiri("<!DOCTYPE html>\n<html><head><meta charset=\"utf-8\"></head></html>"), ());

  TEST(!DecodeSiri("{\"Siri\": {"), ());
  TEST(!DecodeSiri("{\"estimatedJourneyVersionFrame\": []} trailing"), ());

  TEST(!DecodeSiri(""), ());
  TEST(!DecodeSiri(" \t\r\n"), ());
  TEST(!DecodeSiri("\xEF\xBB\xBF"), ());
  TEST(!DecodeSiri("error code: 502"), ());
  TEST(!DecodeSiri(std::string_view("\0\0\0", 3)), ());

  TEST(!DecodeSiri("{\"error\":\"Unauthorized\"}"), ());
  TEST(!DecodeSiri("[]"), ());
  TEST(!DecodeSiri("\"EstimatedTimetableDelivery\""), ());
  TEST(!DecodeSiri("{\"Siri\": {\"ServiceDelivery\": {\"ResponseTimestamp\": \"2026-12-23T18:44:53Z\"}}}"), ());
  TEST(!DecodeSiri("<Error/>"), ());
  TEST(!DecodeSiri("<Siri><ServiceDelivery><ResponseTimestamp>2026-12-23T18:44:53Z</ResponseTimestamp>"
                   "</ServiceDelivery></Siri>"),
       ());

  auto const emptyXml = DecodeSiri(
      "<Siri xmlns=\"http://www.siri.org.uk/siri\"><ServiceDelivery>"
      "<ResponseTimestamp>2026-12-23T18:44:53Z</ResponseTimestamp>"
      "<EstimatedTimetableDelivery version=\"2.0\"/></ServiceDelivery></Siri>");
  TEST(emptyXml, ());
  TEST_EQUAL(emptyXml->m_timestampUtc, 1798051493, ());
  TEST(emptyXml->m_trips.empty(), ());
  TEST(emptyXml->m_alerts.empty(), ());

  auto const emptyJson = DecodeSiri("{\"Siri\": {\"ServiceDelivery\": {\"EstimatedTimetableDelivery\": [{}]}}}");
  TEST(emptyJson, ());
  TEST_EQUAL(emptyJson->m_timestampUtc, 0, ());
  TEST(emptyJson->m_trips.empty(), ());

  TEST(DecodeSiri("{\"Siri\": {\"ServiceDelivery\": {\"EstimatedTimetableDelivery\": []}}}"), ());
  TEST(DecodeSiri("<Siri><ServiceDelivery><SituationExchangeDelivery/></ServiceDelivery></Siri>"), ());
  TEST(DecodeSiri("<Siri><ServiceDelivery><GeneralMessageDelivery/></ServiceDelivery></Siri>"), ());
}

UNIT_TEST(Siri_ErrorCondition)
{
  auto const xml = [](std::string const & delivery, std::string const & content)
  {
    return DecodeSiri("<Siri><ServiceDelivery><" + delivery + ">" + content + "</" + delivery +
                      "></ServiceDelivery></Siri>");
  };
  std::string const unavailable =
      "<Status>false</Status><ErrorCondition><ServiceNotAvailableError><ErrorText>down</ErrorText>"
      "</ServiceNotAvailableError></ErrorCondition>";
  for (std::string const delivery :
       {"EstimatedTimetableDelivery", "SituationExchangeDelivery", "GeneralMessageDelivery"})
  {
    TEST(!xml(delivery, unavailable), (delivery));
    TEST(!xml(delivery, "<ErrorCondition><Description>down</Description></ErrorCondition>"), (delivery));
  }
  TEST(!DecodeSiri(R"({"Siri": {"ServiceDelivery": {"EstimatedTimetableDelivery": [
      {"Status": "false", "ErrorCondition": {"ErrorInformation": {"ErrorText": "down"}}}]}}})"),
       ());

  // The producer answered, and has nothing: that is an empty feed.
  for (std::string const code : {"NoInfoForTopicError", "ParametersIgnoredError", "UnknownExtensionsError"})
  {
    TEST(xml("EstimatedTimetableDelivery", "<ErrorCondition><" + code + "><ErrorText>x</ErrorText></" + code +
                                               "><Description>x</Description></ErrorCondition>"),
         (code));
  }
  // Producers send a false status with real data, and empty members in JSON.
  TEST(xml("EstimatedTimetableDelivery", "<Status>false</Status>"), ());
  TEST(DecodeSiri(R"({"Siri": {"ServiceDelivery": {"EstimatedTimetableDelivery": [{"ErrorCondition": null}]}}})"), ());
  TEST(DecodeSiri(R"({"Siri": {"ServiceDelivery": {"EstimatedTimetableDelivery": [{"ErrorCondition": {}}]}}})"), ());

  // A warning next to journeys does not throw them away.
  auto const partial = DecodeSiri("<Siri><ServiceDelivery><EstimatedTimetableDelivery>" + unavailable +
                                  "<EstimatedJourneyVersionFrame>" + kJourney +
                                  "</EstimatedJourneyVersionFrame></EstimatedTimetableDelivery></ServiceDelivery>"
                                  "</Siri>");
  TEST(partial, ());
  TEST_EQUAL(partial->m_trips.size(), 1, ());
}

UNIT_TEST(Siri_DeeplyNestedJson)
{
  size_t constexpr kDepth = 100000;
  std::string body;
  for (size_t i = 0; i < kDepth; ++i)
    body += "{\"a\":";
  body += "1";
  body.append(kDepth, '}');
  TEST(!DecodeSiri(body), ());
}

UNIT_TEST(Siri_TruncatedFileIsUnreadable)
{
  // Long enough for the cut to fall after several 64 KiB blocks.
  std::string journeys;
  while (journeys.size() < 300 * 1024)
    journeys += kJourney;
  std::string const valid = XmlDocument(journeys);

  std::string const path = WriteTmpFile("siri_decoder_tests_truncated.xml", valid.substr(0, valid.size() / 2));
  SCOPE_GUARD(cleanup, [&] { base::DeleteFileX(path); });
  TEST(!DecodeSiriFile(path), ());
  TEST(!DecodeFeedFile(RealtimeFeed::Spec::Siri, path), ());
}

UNIT_TEST(Siri_FileMatchesString)
{
  std::string journeys;
  while (journeys.size() < 300 * 1024)
    journeys += kJourney;
  std::string const xml = XmlDocument(journeys);
  auto const expected = DecodeSiri(xml);
  TEST(expected, ());
  TEST_GREATER(expected->m_trips.size(), 100, ());

  std::string const xmlPath = WriteTmpFile("siri_decoder_tests.xml", " \n" + xml);
  SCOPE_GUARD(cleanupXml, [&] { base::DeleteFileX(xmlPath); });
  auto const fromFile = DecodeSiriFile(xmlPath);
  TEST(fromFile, ());
  TEST_EQUAL(Describe(*fromFile), Describe(*expected), ());
  auto const dispatched = DecodeFeedFile(RealtimeFeed::Spec::Siri, xmlPath);
  TEST(dispatched, ());
  TEST_EQUAL(Describe(*dispatched), Describe(*expected), ());

  std::string const json = R"({"estimatedJourneyVersionFrame": [{"estimatedVehicleJourney": [
      {"datedVehicleJourneyRef": {"value": "T1"}, "cancellation": true}]}]})";
  std::string const jsonPath = WriteTmpFile("siri_decoder_tests.json", json);
  SCOPE_GUARD(cleanupJson, [&] { base::DeleteFileX(jsonPath); });
  auto const jsonFromFile = DecodeSiriFile(jsonPath);
  TEST(jsonFromFile, ());
  TEST_EQUAL(Describe(*jsonFromFile), Describe(*DecodeSiri(json)), ());
  TEST_EQUAL(jsonFromFile->m_trips.size(), 1, ());
}

UNIT_TEST(Siri_MissingOrEmptyFile)
{
  TEST(!DecodeSiriFile(GetPlatform().TmpPathForFile("siri_decoder_tests_missing.xml")), ());
  TEST(!DecodeFeedFile(RealtimeFeed::Spec::GtfsRt, GetPlatform().TmpPathForFile("siri_decoder_tests_missing.pb")), ());

  std::string const path = WriteTmpFile("siri_decoder_tests_empty.xml", "");
  SCOPE_GUARD(cleanup, [&] { base::DeleteFileX(path); });
  TEST(!DecodeSiriFile(path), ());
}

UNIT_TEST(Siri_DecodeFeedFileReadsGtfsRt)
{
  using tests_support::Field;
  // FeedMessage.header = 1 (timestamp = 3), entity = 2 (id = 1, trip_update = 3 (trip = 1 (trip_id = 1))).
  std::string const bytes = Field(1, Field(1, "2.0") + Field(3, uint64_t{1798051493})) +
                            Field(2, Field(1, "e") + Field(3, Field(1, Field(1, "T1"))));
  std::string const path = WriteTmpFile("siri_decoder_tests.pb", bytes);
  SCOPE_GUARD(cleanup, [&] { base::DeleteFileX(path); });

  auto const feed = DecodeFeedFile(RealtimeFeed::Spec::GtfsRt, path);
  TEST(feed, ());
  TEST_EQUAL(feed->m_timestampUtc, 1798051493, ());
  TEST_EQUAL(feed->m_trips.size(), 1, ());
  TEST_EQUAL(feed->m_trips[0].m_tripId, "T1", ());
}

std::string SxDocument(std::string const & situations)
{
  return R"(<?xml version="1.0" encoding="UTF-8" standalone="yes"?>
<Siri xmlns="http://www.siri.org.uk/siri" version="2.0"><ServiceDelivery>
<ResponseTimestamp>2026-12-23T19:08:52.427Z</ResponseTimestamp>
<ProducerRef>PIV_SXlite</ProducerRef>
<SituationExchangeDelivery version="2.0">
<ResponseTimestamp>2026-12-23T19:08:52.427Z</ResponseTimestamp>
<Situations>)" +
         situations + "</Situations></SituationExchangeDelivery></ServiceDelivery></Siri>\n";
}

std::string const kStopSituation = R"(<PtSituationElement><CreationTime>2026-12-23T05:10:42.891Z</CreationTime>
<ParticipantRef>CSO PGE</ParticipantRef>
<SituationNumber>QOM:Broadcast::7106569055745246804:LOC</SituationNumber><Version>2026122305104289</Version>
<Source><SourceType>text</SourceType></Source><Progress>published</Progress>
<ValidityPeriod><StartTime>2026-12-23T06:10:00+01:00</StartTime><EndTime>2026-12-23T23:59:00+01:00</EndTime></ValidityPeriod>
<UndefinedReason /><Severity>slight</Severity><ScopeType>stopPoint</ScopeType>
<Summary xml:lang="FR">Ascenseur hors service à Saint-Dizier.</Summary>
<Description xml:lang="FR">L'ascenseur est hors service dans la gare de Saint-Dizier.</Description>
<Detail xml:lang="FR">&lt;p&gt;L'ascenseur est hors service …&lt;/p&gt;</Detail>
<Consequences><Consequence><Severity>slight</Severity><Affects><StopPoints><AffectedStopPoint>
<StopPointRef>87175000</StopPointRef></AffectedStopPoint></StopPoints></Affects></Consequence></Consequences></PtSituationElement>)";

// A situation with a French summary "S" whose affects are |affects|.
std::string SituationWithAffects(std::string const & affects)
{
  return R"(<PtSituationElement><SituationNumber>N1</SituationNumber><Progress>published</Progress>
<Summary xml:lang="FR">S</Summary>)" +
         affects + "</PtSituationElement>";
}

std::string Describe(std::vector<RtText> const & texts)
{
  std::string res;
  for (auto const & text : texts)
    res += text.m_lang + "=" + text.m_text + ";";
  return res;
}

std::string Describe(RtSelector const & selector)
{
  std::string res = "route=" + selector.m_routeId + " stop=" + selector.m_stopId + " trips=";
  for (auto const & ref : selector.m_tripRefs)
    res += ref + ",";
  return res + " type=" + std::to_string(selector.m_routeType);
}

std::vector<std::string> DescribeSelectors(RtAlert const & alert)
{
  std::vector<std::string> res;
  for (auto const & selector : alert.m_selectors)
    res.push_back(Describe(selector));
  return res;
}

void CheckStopSituation(std::optional<RtFeed> const & feed)
{
  TEST(feed, ());
  TEST_EQUAL(feed->m_timestampUtc, Utc(19, 8, 52), ());
  TEST(feed->m_trips.empty(), ());
  TEST_EQUAL(feed->m_alerts.size(), 1, ());
  auto const & alert = feed->m_alerts[0];
  TEST_EQUAL(alert.m_periods, (std::vector<std::pair<int64_t, int64_t>>{{Utc(5, 10), Utc(22, 59)}}), ());
  TEST_EQUAL(DescribeSelectors(alert), std::vector<std::string>{"route= stop=87175000 trips= type=-1"}, ());
  TEST_EQUAL(Describe(alert.m_title), "FR=Ascenseur hors service à Saint-Dizier.;", ());
  TEST_EQUAL(Describe(alert.m_text), "FR=L'ascenseur est hors service dans la gare de Saint-Dizier.;", ());
}

UNIT_TEST(Siri_SituationForAStop)
{
  CheckStopSituation(DecodeSiri(SxDocument(kStopSituation)));
}

UNIT_TEST(Siri_SituationLanguages)
{
  auto const feed = DecodeSiri(SxDocument(R"(<PtSituationElement><SituationNumber>N1</SituationNumber>
<Summary xml:lang="FR">Voitures &lt;b&gt;Hors&lt;/b&gt;   Quai</Summary><Summary xml:lang="EN">Coaches Off Platform</Summary>
<Summary xml:lang="DE"> </Summary><Affects><Operators><AllOperators/></Operators></Affects></PtSituationElement>)"));
  TEST(feed, ());
  TEST_EQUAL(feed->m_alerts.size(), 1, ());
  TEST_EQUAL(Describe(feed->m_alerts[0].m_title), "FR=Voitures Hors Quai;EN=Coaches Off Platform;", ());
  TEST(feed->m_alerts[0].m_text.empty(), ());
  TEST(feed->m_alerts[0].m_periods.empty(), ());
}

UNIT_TEST(Siri_SituationForJourneys)
{
  auto const feed = DecodeSiri(SxDocument(SituationWithAffects(R"(<Consequences><Consequence><Affects>
<VehicleJourneys><AffectedVehicleJourney><VehicleJourneyRef>876366</VehicleJourneyRef>
<Operator><OperatorRef>1187</OperatorRef></Operator><LineRef>FR:Line::L1:</LineRef>
<TrainNumbers><TrainNumberRef>876366</TrainNumberRef></TrainNumbers>
<Route><StopPoints><AffectedOnly>true</AffectedOnly><AffectedStopPoint><StopPointRef>87773002</StopPointRef>
</AffectedStopPoint></StopPoints></Route></AffectedVehicleJourney>
<AffectedVehicleJourney><FramedVehicleJourneyRef><DataFrameRef>2026-12-23</DataFrameRef>
<DatedVehicleJourneyRef>FR:VehicleJourney::9:LOC</DatedVehicleJourneyRef></FramedVehicleJourneyRef>
<TrainNumbers><TrainNumberRef>9</TrainNumberRef><TrainNumberRef>10</TrainNumberRef></TrainNumbers>
</AffectedVehicleJourney></VehicleJourneys></Affects></Consequence></Consequences>)")));
  TEST(feed, ());
  TEST(feed->m_trips.empty(), ());
  TEST_EQUAL(feed->m_alerts.size(), 1, ());
  TEST_EQUAL(DescribeSelectors(feed->m_alerts[0]),
             (std::vector<std::string>{"route= stop= trips=876366, type=-1",
                                       "route= stop= trips=FR:VehicleJourney::9:LOC,9,10, type=-1"}),
             ());
}

UNIT_TEST(Siri_SituationForLinesAndNetwork)
{
  auto const lines = DecodeSiri(SxDocument(SituationWithAffects(R"(<Affects><Networks><AffectedNetwork>
<NetworkRef>N</NetworkRef><AffectedLine><LineRef>FR:Line::A:</LineRef>
<Routes><AffectedRoute><StopPoints><AffectedStopPoint><StopPointRef>X</StopPointRef></AffectedStopPoint></StopPoints>
</AffectedRoute></Routes></AffectedLine>
<AffectedLine><LineRef>FR:Line::B:</LineRef></AffectedLine></AffectedNetwork></Networks></Affects>)")));
  TEST(lines, ());
  TEST_EQUAL(lines->m_alerts.size(), 1, ());
  TEST_EQUAL(
      DescribeSelectors(lines->m_alerts[0]),
      (std::vector<std::string>{"route=FR:Line::A: stop= trips= type=-1", "route=FR:Line::B: stop= trips= type=-1"}),
      ());

  std::string const kWholeNetwork = "route= stop= trips= type=-1";
  for (std::string const affects :
       {"<Affects><Operators><AllOperators/></Operators></Affects>",
        "<Affects><Networks><AffectedNetwork><AllLines/></AffectedNetwork></Networks></Affects>",
        "<Affects><VehicleJourneys><AffectedVehicleJourney/></VehicleJourneys></Affects>"})
  {
    auto const network = DecodeSiri(SxDocument(SituationWithAffects(affects)));
    TEST(network, (affects));
    TEST_EQUAL(network->m_alerts.size(), 1, (affects));
    TEST_EQUAL(DescribeSelectors(network->m_alerts[0]), std::vector<std::string>{kWholeNetwork}, (affects));
  }

  // What the app cannot read must not widen to the whole network, nor a situation that names no scope.
  for (std::string const affects :
       {"<Affects/>", "",
        "<Affects><StopPlaces><AffectedStopPlace><StopPlaceRef>P</StopPlaceRef></AffectedStopPlace></StopPlaces>"
        "</Affects>",
        "<Affects><VehicleJourneys><AffectedVehicleJourney><JourneyName>Le train</JourneyName>"
        "</AffectedVehicleJourney></VehicleJourneys></Affects>"})
  {
    auto const unreadable = DecodeSiri(SxDocument(SituationWithAffects(affects)));
    TEST(unreadable, (affects));
    TEST(unreadable->m_alerts.empty(), (affects));
  }
}

UNIT_TEST(Siri_SituationsDropped)
{
  auto const feed = DecodeSiri(SxDocument(
      SituationWithAffects("<Affects><Operators><AllOperators/></Operators></Affects>") +
      R"(<PtSituationElement><Progress>closed</Progress><Summary xml:lang="FR">Fini</Summary></PtSituationElement>
<PtSituationElement><Summary xml:lang="FR">  </Summary><Detail xml:lang="FR">Seulement le détail</Detail></PtSituationElement>
<PtSituationElement/>)"));
  TEST(feed, ());
  TEST_EQUAL(feed->m_alerts.size(), 1, ());
  TEST_EQUAL(Describe(feed->m_alerts[0].m_title), "FR=S;", ());

  auto const empty = DecodeSiri(SxDocument(""));
  TEST(empty, ());
  TEST(empty->m_alerts.empty(), ());
}

UNIT_TEST(Siri_SituationJson)
{
  CheckStopSituation(DecodeSiri(R"({"Siri": {"ServiceDelivery": {
    "ResponseTimestamp": "2026-12-23T19:08:52.427Z",
    "SituationExchangeDelivery": [{
      "ResponseTimestamp": "2026-12-23T19:08:52.427Z",
      "Situations": {"PtSituationElement": [{
        "CreationTime": "2026-12-23T05:10:42.891Z",
        "SituationNumber": {"value": "QOM:Broadcast::7106569055745246804:LOC"},
        "Progress": "published",
        "ValidityPeriod": [{"StartTime": "2026-12-23T06:10:00+01:00", "EndTime": "2026-12-23T23:59:00+01:00"}],
        "Severity": "slight",
        "Summary": [{"value": "Ascenseur hors service à Saint-Dizier.", "lang": "FR"}],
        "Description": [{"value": "L'ascenseur est hors service dans la gare de Saint-Dizier.", "lang": "FR"}],
        "Detail": [{"value": "<p>L'ascenseur est hors service …</p>", "lang": "FR"}],
        "Consequences": {"Consequence": [{"Severity": "slight", "Affects": {
          "StopPoints": {"AffectedStopPoint": [{"StopPointRef": {"value": "87175000"}}]},
          "VehicleJourneys": {"AffectedVehicleJourney": []}}}]}
      }]}
    }]
  }}})"));

  // camelCase, without the Siri wrapper.
  CheckStopSituation(DecodeSiri(R"({
    "responseTimestamp": "2026-12-23T19:08:52.427Z",
    "situationExchangeDelivery": [{"situations": {"ptSituationElement": [{
      "validityPeriod": [{"startTime": "2026-12-23T06:10:00+01:00", "endTime": "2026-12-23T23:59:00+01:00"}],
      "summary": [{"value": "Ascenseur hors service à Saint-Dizier.", "lang": "FR"}],
      "description": [{"value": "L'ascenseur est hors service dans la gare de Saint-Dizier.", "lang": "FR"}],
      "affects": {"stopPoints": {"affectedStopPoint": [{"stopPointRef": {"value": "87175000"}}]}}
    }]}}]
  })"));
}

std::string const kTbmMessages = R"({"Siri": {"ServiceDelivery": {"Version": "2.0", "ProducerRef": "bordeaux",
  "GeneralMessageDelivery": [{"ResponseTimestamp": "2026-12-23T19:09:56Z", "Version": "2.0", "Status": false,
    "GeneralMessage": [
      {"InfoMessageIdentifier": {"value": "bordeaux:InfoMessage:28357:LOC"}, "InfoMessageVersion": 1797951893,
       "InfoChannelRef": {"value": "Perturbation"}, "ValidUntilTime": "2026-12-23T22:59:00Z",
       "Content": {"LineRef": [{"value": "bordeaux:Line:01:LOC"}, {"value": "bordeaux:Line:16:LOC"}],
         "StopPointRef": [],
         "Message": [
           {"MessageType": "shortMessage", "MessageText": {"value": "Bordeaux : Travaux rue Judaique", "lang": "fr"}},
           {"MessageType": "longMessage",
            "MessageText": {"value": "Du lundi 4 au\n\tvendredi 15 janvier <b>inclus</b>", "lang": "fr"}}]},
       "formatRef": "France"},
      {"InfoMessageIdentifier": {"value": "bordeaux:InfoMessage:2:LOC"}, "InfoChannelRef": {"value": "Information"},
       "Content": {"LineRef": [], "StopPointRef": [{"value": "bordeaux:StopPoint:BP:9829:LOC"}],
         "Message": [{"MessageType": "longMessage", "MessageText": {"value": "Arrêt déplacé", "lang": "fr"}}]}},
      {"InfoChannelRef": {"value": "Commercial"},
       "Content": {"Message": [{"MessageType": "shortMessage", "MessageText": {"value": "Promo", "lang": "fr"}}]}},
      {"Content": {"LineRef": [], "StopPointRef": [],
         "Message": [{"MessageType": "shortMessage", "MessageText": {"value": "Tout le réseau", "lang": "fr"}}]}}
    ]}]}}})";

void CheckTbmMessages(std::optional<RtFeed> const & feed)
{
  TEST(feed, ());
  TEST_EQUAL(feed->m_timestampUtc, Utc(19, 9, 56), ());
  TEST(feed->m_trips.empty(), ());
  TEST_EQUAL(feed->m_alerts.size(), 3, ());

  auto const & lines = feed->m_alerts[0];
  TEST_EQUAL(lines.m_periods, (std::vector<std::pair<int64_t, int64_t>>{{0, Utc(22, 59)}}), ());
  TEST_EQUAL(DescribeSelectors(lines),
             (std::vector<std::string>{"route=bordeaux:Line:01:LOC stop= trips= type=-1",
                                       "route=bordeaux:Line:16:LOC stop= trips= type=-1"}),
             ());
  TEST_EQUAL(Describe(lines.m_title), "fr=Bordeaux : Travaux rue Judaique;", ());
  TEST_EQUAL(Describe(lines.m_text), "fr=Du lundi 4 au vendredi 15 janvier inclus;", ());

  auto const & stop = feed->m_alerts[1];
  TEST(stop.m_periods.empty(), ());
  TEST_EQUAL(DescribeSelectors(stop),
             std::vector<std::string>{"route= stop=bordeaux:StopPoint:BP:9829:LOC trips= type=-1"}, ());
  TEST_EQUAL(Describe(stop.m_title), "fr=Arrêt déplacé;", ());
  TEST(stop.m_text.empty(), ());

  auto const & network = feed->m_alerts[2];
  TEST_EQUAL(DescribeSelectors(network), std::vector<std::string>{"route= stop= trips= type=-1"}, ());
  TEST_EQUAL(Describe(network.m_title), "fr=Tout le réseau;", ());
}

UNIT_TEST(Siri_GeneralMessageJson)
{
  CheckTbmMessages(DecodeSiri(kTbmMessages));
}

UNIT_TEST(Siri_GeneralMessageXml)
{
  std::string const xml = R"(<?xml version="1.0" encoding="UTF-8"?>
<Siri xmlns="http://www.siri.org.uk/siri" version="2.0"><ServiceDelivery>
<ResponseTimestamp>2026-12-23T19:09:56Z</ResponseTimestamp>
<GeneralMessageDelivery version="2.0"><ResponseTimestamp>2026-12-23T19:09:56Z</ResponseTimestamp>
<InfoMessage formatRef="France"><InfoMessageIdentifier>bordeaux:InfoMessage:28357:LOC</InfoMessageIdentifier>
<InfoChannelRef>Perturbation</InfoChannelRef><ValidUntilTime>2026-12-23T22:59:00Z</ValidUntilTime>
<Content><LineRef>bordeaux:Line:01:LOC</LineRef><LineRef>bordeaux:Line:16:LOC</LineRef>
<Message><MessageType>shortMessage</MessageType><MessageText xml:lang="fr">Bordeaux : Travaux rue Judaique</MessageText></Message>
<Message><MessageType>longMessage</MessageType><MessageText xml:lang="fr">Du lundi 4 au
	vendredi 15 janvier &lt;b&gt;inclus&lt;/b&gt;</MessageText></Message></Content></InfoMessage>
<GeneralMessage><InfoChannelRef>Information</InfoChannelRef>
<Content><StopPointRef>bordeaux:StopPoint:BP:9829:LOC</StopPointRef>
<Message><MessageType>longMessage</MessageType><MessageText xml:lang="fr">Arrêt déplacé</MessageText></Message>
</Content></GeneralMessage>
<InfoMessage><InfoChannelRef>Commercial</InfoChannelRef><Content><Message><MessageType>shortMessage</MessageType>
<MessageText xml:lang="fr">Promo</MessageText></Message></Content></InfoMessage>
<InfoMessage><Content><Message><MessageType>shortMessage</MessageType>
<MessageText xml:lang="fr">Tout le réseau</MessageText></Message></Content></InfoMessage>
</GeneralMessageDelivery></ServiceDelivery></Siri>
)";
  CheckTbmMessages(DecodeSiri(xml));
}

UNIT_TEST(Siri_GeneralMessageChannels)
{
  auto const message = [](std::string const & channel)
  {
    return R"({"GeneralMessageDelivery": [{"GeneralMessage": [{)" + channel +
           R"("Content": {"Message": [{"MessageType": "shortMessage", "MessageText": {"value": "M"}}]}}]}]})";
  };
  auto const count = [&message](std::string const & channel)
  {
    auto const feed = DecodeSiri(message(channel));
    TEST(feed, (channel));
    return feed->m_alerts.size();
  };
  TEST_EQUAL(count(R"("InfoChannelRef": {"value": "Perturbation"},)"), 1, ());
  TEST_EQUAL(count(R"("InfoChannelRef": {"value": "Information"},)"), 1, ());
  TEST_EQUAL(count(""), 1, ());
  TEST_EQUAL(count(R"("InfoChannelRef": {"value": "Commercial"},)"), 0, ());

  auto const feed = DecodeSiri(message(""));
  TEST_EQUAL(Describe(feed->m_alerts[0].m_title), "=M;", ());
}

UNIT_TEST(Siri_MixedDeliveries)
{
  std::string const xml = R"(<?xml version="1.0" encoding="UTF-8"?>
<Siri xmlns="http://www.siri.org.uk/siri" version="2.0"><ServiceDelivery>
<ResponseTimestamp>2026-12-23T18:44:53.422Z</ResponseTimestamp>
<EstimatedTimetableDelivery version="2.0"><EstimatedJourneyVersionFrame>)" +
                          kJourney + R"(</EstimatedJourneyVersionFrame></EstimatedTimetableDelivery>
<SituationExchangeDelivery version="2.0"><Situations>)" +
                          kStopSituation + R"(</Situations></SituationExchangeDelivery>
</ServiceDelivery></Siri>)";
  auto const feed = DecodeSiri(xml);
  TEST(feed, ());
  TEST_EQUAL(feed->m_trips.size(), 1, ());
  TEST_EQUAL(feed->m_trips[0].m_tripId, "FR:VehicleJourney::8494:LOC", ());
  TEST_EQUAL(feed->m_trips[0].m_stops.size(), 2, ());
  TEST_EQUAL(feed->m_alerts.size(), 1, ());
  TEST_EQUAL(DescribeSelectors(feed->m_alerts[0]), std::vector<std::string>{"route= stop=87175000 trips= type=-1"}, ());
}

UNIT_TEST(Siri_SituationFileMatchesString)
{
  std::string const xml = SxDocument(kStopSituation);
  std::string const path = WriteTmpFile("siri_sx_test.xml", xml);
  SCOPE_GUARD(removeFile, [&path] { base::DeleteFileX(path); });
  CheckStopSituation(DecodeSiriFile(path));
}
}  // namespace siri_decoder_tests

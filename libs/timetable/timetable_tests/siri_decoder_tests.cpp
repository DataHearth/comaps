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
}  // namespace siri_decoder_tests

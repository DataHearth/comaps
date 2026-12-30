#include "testing/testing.hpp"

#include "timetable/departures.hpp"
#include "timetable/netex_importer.hpp"

#include "platform/platform.hpp"

#include "coding/file_writer.hpp"
#include "coding/internal/file_data.hpp"
#include "coding/zip_creator.hpp"

#include "base/scope_guard.hpp"

#include <algorithm>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace netex_importer_tests
{
using namespace timetable;

using Files = std::vector<std::pair<std::string, std::string>>;

class MemoryNetexSource : public NetexSource
{
public:
  explicit MemoryNetexSource(Files files) : m_files(std::move(files)) {}

  std::vector<std::string> XmlFiles() override
  {
    std::vector<std::string> names;
    for (auto const & file : m_files)
      names.push_back(file.first);
    return names;
  }

  void Read(std::string const & file, std::function<void(char const *, size_t)> const & onBlock) override
  {
    for (auto const & [name, contents] : m_files)
      if (name == file)
        onBlock(contents.data(), contents.size());
  }

private:
  Files m_files;
};

// The pieces of a document in the French profile; a test replaces the ones it is about.
struct Doc
{
  std::string m_organisations = R"(
    <Operator id="FR:Operator::1" version="any">
      <PublicCode>1187</PublicCode>
      <Name>SNCF VOYAGEURS</Name>
    </Operator>
    <Operator id="FR:Operator::2" version="any">
      <Name>CFF</Name>
    </Operator>)";

  std::string m_stopPlaces;

  std::string m_line = R"(
    <Line id="FR:Line::K" version="any">
      <Name>Brive - Toulouse</Name>
      <TransportMode>rail</TransportMode>
      <PublicCode>K</PublicCode>
    </Line>)";

  std::string m_stopPoints = R"(
    <ScheduledStopPoint id="FR:ScheduledStopPoint::A" version="1">
      <ValidBetween>
        <FromDate>2026-01-01T00:00:00</FromDate>
      </ValidBetween>
      <Name lang="fr">Brive</Name>
      <Location srsName="EPSG::4326">
        <Longitude>1.528</Longitude>
        <Latitude>45.152</Latitude>
      </Location>
    </ScheduledStopPoint>
    <ScheduledStopPoint id="FR:ScheduledStopPoint::B" version="1">
      <Name lang="fr">Toulouse Matabiau</Name>
      <Location srsName="EPSG::4326">
        <Longitude>1.453</Longitude>
        <Latitude>43.611</Latitude>
      </Location>
    </ScheduledStopPoint>)";

  std::string m_assignments;

  std::string m_patternElement = "ServiceJourneyPattern";

  std::string m_points = PointInPattern("A", 1) + PointInPattern("B", 2);

  std::string m_publicationTimestamp;

  std::string m_calendar = R"(
          <dayTypes>
            <DayType id="FR:DayType:1:" version="any"/>
          </dayTypes>
          <operatingPeriods>
            <UicOperatingPeriod id="FR:OperatingPeriod:1" version="any">
              <FromDate>2026-12-22T00:00:00</FromDate>
              <ToDate>2026-12-24T23:59:59</ToDate>
              <ValidDayBits>101</ValidDayBits>
            </UicOperatingPeriod>
          </operatingPeriods>
          <dayTypeAssignments>
            <DayTypeAssignment id="FR:DayTypeAssignment:1" version="any" order="1">
              <OperatingPeriodRef ref="FR:OperatingPeriod:1" />
              <DayTypeRef ref="FR:DayType:1:" />
            </DayTypeAssignment>
          </dayTypeAssignments>)";

  std::string m_journeys = Journey("J1", "rail", "planned", R"(
        <TimetabledPassingTime>
          <PointInJourneyPatternRef ref="FR:Point::A_P1" />
          <DepartureTime>08:00:00</DepartureTime>
        </TimetabledPassingTime>
        <TimetabledPassingTime>
          <PointInJourneyPatternRef ref="FR:Point::B_P1" />
          <ArrivalTime>10:15:00</ArrivalTime>
        </TimetabledPassingTime>)");

  static std::string Journey(std::string const & id, std::string const & mode, std::string const & alteration,
                             std::string const & passingTimes)
  {
    return R"(
    <ServiceJourney id="FR:ServiceJourney::)" +
           id + R"(" version="any" status="active">
      <ValidBetween>
        <FromDate>2026-01-01T00:00:00</FromDate>
      </ValidBetween>
      <TransportMode>)" +
           mode + R"(</TransportMode>
      <ServiceAlteration>)" +
           alteration + R"(</ServiceAlteration>
      <DepartureTime>03:00:00</DepartureTime>
      <dayTypes>
        <DayTypeRef ref="FR:DayType:1:" />
      </dayTypes>
      <JourneyPatternRef ref="FR:ServiceJourneyPattern::P1" />
      <LineRef ref="FR:Line::K" version="any"/>
      <passingTimes>)" +
           passingTimes + R"(
      </passingTimes>
    </ServiceJourney>)";
  }

  // |rules| goes after the reference to the stop, where the standard puts ForAlighting and ForBoarding.
  static std::string PointInPattern(std::string const & stop, int order, std::string const & rules = {})
  {
    return R"(
                <StopPointInJourneyPattern id="FR:Point::)" +
           stop + R"(_P1" version="any" order=")" + std::to_string(order) + R"(">
                  <ScheduledStopPointRef ref="FR:ScheduledStopPoint::)" +
           stop + R"("/>)" + rules + R"(
                </StopPointInJourneyPattern>)";
  }

  std::string Xml() const
  {
    return R"(<?xml version="1.0" encoding="utf-8"?>
<PublicationDelivery version="1.09" xmlns="http://www.netex.org.uk/netex">)" +
           m_publicationTimestamp + R"(
  <dataObjects>
    <CompositeFrame id="FR:1:CompositeFrame:1" version="any">
      <FrameDefaults>
        <DefaultLocale>
          <TimeZoneOffset>+1</TimeZoneOffset>
        </DefaultLocale>
      </FrameDefaults>
      <frames>
        <ResourceFrame id="FR:1:ResourceFrame:1" version="any">
          <organisations>)" +
           m_organisations + R"(
          </organisations>
        </ResourceFrame>
        <SiteFrame id="FR:1:SiteFrame:1" version="any">
          <stopPlaces>)" +
           m_stopPlaces + R"(
          </stopPlaces>
        </SiteFrame>
        <ServiceFrame id="FR:1:ServiceFrame:1" version="any">
          <lines>)" +
           m_line + R"(
          </lines>
          <destinationDisplays>
            <DestinationDisplay id="FR:DestinationDisplay::1" version="any">
              <SideText>Toulouse (side)</SideText>
              <FrontText>Toulouse</FrontText>
            </DestinationDisplay>
          </destinationDisplays>
          <scheduledStopPoints>)" +
           m_stopPoints + R"(
          </scheduledStopPoints>
          <stopAssignments>)" +
           m_assignments + R"(
          </stopAssignments>
          <journeyPatterns>
            <)" +
           m_patternElement + R"( id="FR:ServiceJourneyPattern::P1" version="any">
              <DestinationDisplayRef ref="FR:DestinationDisplay::1"/>
              <pointsInSequence>)" +
           m_points + R"(
              </pointsInSequence>
            </)" +
           m_patternElement + R"(>
          </journeyPatterns>
        </ServiceFrame>
        <ServiceCalendarFrame id="FR:1:ServiceCalendarFrame:1" version="any">)" +
           m_calendar + R"(
        </ServiceCalendarFrame>
        <TimetableFrame id="FR:1:TimetableFrame:1" version="any">
          <vehicleJourneys>)" +
           m_journeys + R"(
          </vehicleJourneys>
        </TimetableFrame>
      </frames>
    </CompositeFrame>
  </dataObjects>
</PublicationDelivery>
)";
  }
};

ImportReport Import(Doc const & doc, Timetable & tt)
{
  MemoryNetexSource src({{"export.xml", doc.Xml()}});
  return ImportNetex(src, tt);
}

std::string StopPointWithoutLocation(std::string const & id, std::string const & name)
{
  return "<ScheduledStopPoint id=\"FR:ScheduledStopPoint::" + id + "\" version=\"1\">" + name + "</ScheduledStopPoint>";
}

std::string StopPlace(std::string const & id, std::string const & name, std::string const & lon,
                      std::string const & lat)
{
  return R"(
    <StopPlace id="FR::LMO:)" +
         id + R"(:" version="1">
      <Name lang="fr">)" +
         name + R"(</Name>
      <Centroid>
        <Location srsName="EPSG::4326">
          <Longitude>)" +
         lon + R"(</Longitude>
          <Latitude>)" +
         lat + R"(</Latitude>
        </Location>
      </Centroid>
      <PostalAddress id="FR:PostalAddress::)" +
         id + R"(" version="1">
        <Name>Somewhere else</Name>
      </PostalAddress>
      <Locale>
        <TimeZoneOffset>+1</TimeZoneOffset>
        <TimeZone>CET</TimeZone>
      </Locale>
    </StopPlace>)";
}

std::string Assignment(std::string const & stopPoint, std::string const & stopPlace)
{
  return R"(
    <PassengerStopAssignment id="FR:PassengerStopAssignment:)" +
         stopPoint + R"(" version="1" order="1">
      <ScheduledStopPointRef ref="FR:ScheduledStopPoint::)" +
         stopPoint + R"("/>
      <StopPlaceRef ref="FR::LMO:)" +
         stopPlace + R"(:"/>
    </PassengerStopAssignment>)";
}

void TestFranceProfile(ImportReport const & report, Timetable const & tt)
{
  TEST_EQUAL(report.m_status, ImportReport::Status::Ok, (report.m_detail));
  TEST_EQUAL(report.m_skippedTrips, 0, ());
  TEST_EQUAL(report.m_skippedStopTimes, 0, ());

  TEST_EQUAL(tt.StopCount(), 2, ());
  TEST_EQUAL(tt.StopId(0), "FR:ScheduledStopPoint::A", ());
  TEST_EQUAL(tt.StopName(0), "Brive", ());
  TEST_ALMOST_EQUAL_ABS(tt.StopPos(0).m_lat, 45.152, 1e-9, ());
  TEST_ALMOST_EQUAL_ABS(tt.StopPos(0).m_lon, 1.528, 1e-9, ());
  TEST_EQUAL(tt.StopName(1), "Toulouse Matabiau", ());
  TEST_ALMOST_EQUAL_ABS(tt.StopPos(1).m_lat, 43.611, 1e-9, ());
  TEST_ALMOST_EQUAL_ABS(tt.StopPos(1).m_lon, 1.453, 1e-9, ());

  TEST_EQUAL(tt.Routes().size(), 1, ());
  TEST_EQUAL(tt.Routes()[0].m_shortName, "K", ());
  TEST_EQUAL(tt.Routes()[0].m_longName, "Brive - Toulouse", ());
  TEST_EQUAL(tt.Routes()[0].m_type, 2, ());

  TEST_EQUAL(tt.PatternCount(), 1, ());
  TEST_EQUAL(tt.TripsOf(0).size(), 1, ());
  auto const & trip = tt.TripsOf(0)[0];
  TEST_EQUAL(tt.TripId(trip), "FR:ServiceJourney::J1", ());
  TEST_EQUAL(tt.Headsign(trip), "Toulouse", ());
  // The journey's own DepartureTime is not a passing time.
  TEST_EQUAL(tt.DepartureSec(trip, 0), 8 * 3600, ());
  TEST_EQUAL(tt.DepartureSec(trip, 1), 10 * 3600 + 15 * 60, ());
  TEST(tt.IsActive(trip.m_service, Date{2026, 12, 22}), ());
  TEST(!tt.IsActive(trip.m_service, Date{2026, 12, 23}), ());
  TEST(tt.IsActive(trip.m_service, Date{2026, 12, 24}), ());
}

UNIT_TEST(NetexImport_FranceProfile)
{
  Timetable tt;
  auto const report = Import(Doc(), tt);
  TestFranceProfile(report, tt);
}

UNIT_TEST(NetexImport_PrefixedElements)
{
  std::string xml = Doc().Xml();
  size_t const declarationEnd = xml.find("?>");
  TEST_NOT_EQUAL(declarationEnd, std::string::npos, ());
  for (size_t pos = xml.find('<', declarationEnd); pos != std::string::npos; pos = xml.find('<', pos + 1))
    xml.insert(xml[pos + 1] == '/' ? pos + 2 : pos + 1, "netex:");
  std::string const defaultNamespace = "xmlns=";
  size_t const namespacePos = xml.find(defaultNamespace);
  TEST_NOT_EQUAL(namespacePos, std::string::npos, ());
  xml.replace(namespacePos, defaultNamespace.size(), "xmlns:netex=");
  TEST_NOT_EQUAL(xml.find("<netex:ServiceJourney "), std::string::npos, ());
  TEST_NOT_EQUAL(xml.find("</netex:TimetabledPassingTime>"), std::string::npos, ());
  TEST_EQUAL(xml.find("<Name"), std::string::npos, ());

  MemoryNetexSource src({{"export.xml", xml}});
  Timetable tt;
  auto const report = ImportNetex(src, tt);
  TestFranceProfile(report, tt);
}

void UseNordicNames(Doc & doc)
{
  doc.m_patternElement = "JourneyPattern";
  for (size_t pos = doc.m_journeys.find("<PointInJourneyPatternRef"); pos != std::string::npos;
       pos = doc.m_journeys.find("<PointInJourneyPatternRef", pos))
  {
    doc.m_journeys.insert(pos + 1, "Stop");
  }
  TEST_NOT_EQUAL(doc.m_journeys.find("<StopPointInJourneyPatternRef"), std::string::npos, ());
}

std::string QuayAssignment(std::string const & stopPoint)
{
  return R"(
    <PassengerStopAssignment id="NSR:PassengerStopAssignment:)" +
         stopPoint + R"(" version="1" order="1">
      <ScheduledStopPointRef ref="FR:ScheduledStopPoint::)" +
         stopPoint + R"("/>
      <QuayRef ref="NSR:Quay:)" +
         stopPoint + R"("/>
    </PassengerStopAssignment>)";
}

UNIT_TEST(NetexImport_NordicJourneyPattern)
{
  Doc doc;
  UseNordicNames(doc);
  Timetable tt;
  auto const report = Import(doc, tt);
  TEST_EQUAL(report.m_status, ImportReport::Status::Ok, (report.m_detail));
  TEST_EQUAL(tt.PatternCount(), 1, ());
  TEST_EQUAL(tt.Pattern(0).size(), 2, ());
  // The destination display is named by the pattern alone; without it the headsign is the last stop.
  TEST_EQUAL(tt.Headsign(tt.TripsOf(0)[0]), "Toulouse", ());
}

UNIT_TEST(NetexImport_NordicDisplayOnTheFirstPoint)
{
  Doc doc;
  UseNordicNames(doc);
  std::string xml = doc.Xml();
  std::string const patternDisplay = R"(<DestinationDisplayRef ref="FR:DestinationDisplay::1"/>)";
  size_t const pos = xml.find(patternDisplay);
  TEST_NOT_EQUAL(pos, std::string::npos, ());
  xml.erase(pos, patternDisplay.size());
  auto const addToPoint = [&xml](std::string const & stopPoint, std::string const & display)
  {
    std::string const ref = R"(<ScheduledStopPointRef ref="FR:ScheduledStopPoint::)" + stopPoint + R"("/>)";
    size_t const at = xml.find(ref);
    TEST_NOT_EQUAL(at, std::string::npos, ());
    xml.insert(at + ref.size(), R"(<DestinationDisplayRef ref="FR:DestinationDisplay::)" + display + R"("/>)");
  };
  addToPoint("A", "1");
  // Has no FrontText: taken instead of the first, it would leave the headsign to the last stop.
  addToPoint("B", "2");

  MemoryNetexSource src({{"export.xml", xml}});
  Timetable tt;
  auto const report = ImportNetex(src, tt);
  TEST_EQUAL(report.m_status, ImportReport::Status::Ok, (report.m_detail));
  TEST_EQUAL(tt.Headsign(tt.TripsOf(0)[0]), "Toulouse", ());
}

UNIT_TEST(NetexImport_NordicStopsOnQuaysOnly)
{
  Doc doc;
  UseNordicNames(doc);
  doc.m_stopPoints = StopPointWithoutLocation("A", "<Name>Alta</Name>") + StopPointWithoutLocation("B", "");
  doc.m_assignments = QuayAssignment("A") + QuayAssignment("B");
  Timetable tt;
  auto const report = Import(doc, tt);
  TEST_EQUAL(report.m_status, ImportReport::Status::MissingStops, ());
  TEST_EQUAL(report.m_detail, "FR:ScheduledStopPoint::A", ());
}

UNIT_TEST(NetexImport_NordicCalendar)
{
  // 2026-12-21 is a Monday.
  auto const activeDays = [](std::string const & assignments)
  {
    Doc doc;
    doc.m_calendar = R"(
          <dayTypes>
            <DayType id="FR:DayType:1:" version="1">
              <properties>
                <PropertyOfDay>
                  <DaysOfWeek>Monday Wednesday</DaysOfWeek>
                </PropertyOfDay>
              </properties>
            </DayType>
          </dayTypes>
          <operatingPeriods>
            <OperatingPeriod id="FR:OperatingPeriod:1" version="1">
              <FromDate>2026-12-21T00:00:00</FromDate>
              <ToDate>2026-12-27T00:00:00</ToDate>
            </OperatingPeriod>
          </operatingPeriods>
          <dayTypeAssignments>
            <DayTypeAssignment id="FR:DayTypeAssignment:1" version="1" order="1">
              <OperatingPeriodRef ref="FR:OperatingPeriod:1" />
              <DayTypeRef ref="FR:DayType:1:" version="1" />
            </DayTypeAssignment>)" +
                     assignments + R"(
          </dayTypeAssignments>)";
    Timetable tt;
    auto const report = Import(doc, tt);
    TEST_EQUAL(report.m_status, ImportReport::Status::Ok, (report.m_detail));
    TEST_EQUAL(tt.PatternCount(), 1, ());
    auto const service = tt.TripsOf(0)[0].m_service;
    std::vector<int> days;
    for (int day = 14; day <= 31; ++day)
      if (tt.IsActive(service, Date{2026, 12, static_cast<uint8_t>(day)}))
        days.push_back(day);
    return days;
  };
  auto const dateAssignment = [](std::string const & date, std::string const & isAvailable)
  {
    return R"(
            <DayTypeAssignment id="FR:DayTypeAssignment:)" +
           date + R"(" version="1" order="2">
              <Date>)" +
           date + R"(</Date>
              <DayTypeRef ref="FR:DayType:1:" version="1" />)" +
           isAvailable + R"(
            </DayTypeAssignment>)";
  };

  TEST_EQUAL(activeDays(""), (std::vector<int>{21, 23}), ());
  TEST_EQUAL(activeDays(dateAssignment("2026-12-25", "")), (std::vector<int>{21, 23, 25}), ());
  TEST_EQUAL(activeDays(dateAssignment("2026-12-25", "<isAvailable>true</isAvailable>")),
             (std::vector<int>{21, 23, 25}), ());
  TEST_EQUAL(activeDays(dateAssignment("2026-12-23", "<isAvailable>false</isAvailable>")), (std::vector<int>{21}), ());
  TEST_EQUAL(activeDays(dateAssignment("2026-12-23", "<isAvailable>0</isAvailable>")), (std::vector<int>{21}), ());
  TEST_EQUAL(activeDays(dateAssignment("2026-12-25", "<isAvailable>1</isAvailable>")), (std::vector<int>{21, 23, 25}),
             ());
  // Written before the period it takes a day from, the exclusion still wins.
  TEST_EQUAL(
      activeDays(dateAssignment("2026-12-25", "") + dateAssignment("2026-12-21", "<isAvailable>false</isAvailable>")),
      (std::vector<int>{23, 25}), ());
}

UNIT_TEST(NetexImport_BoundsOpenPeriods)
{
  auto const validity = [](std::string const & fromDate, std::string const & toDate, std::string const & published)
  {
    Doc doc;
    if (!published.empty())
      doc.m_publicationTimestamp = "<PublicationTimestamp>" + published + "</PublicationTimestamp>";
    doc.m_calendar = R"(
          <dayTypes>
            <DayType id="FR:DayType:1:" version="1"/>
          </dayTypes>
          <operatingPeriods>
            <OperatingPeriod id="FR:OperatingPeriod:1" version="1">
              <FromDate>)" +
                     fromDate + "</FromDate>" + toDate + R"(
            </OperatingPeriod>
          </operatingPeriods>
          <dayTypeAssignments>
            <DayTypeAssignment id="FR:DayTypeAssignment:1" version="1" order="1">
              <OperatingPeriodRef ref="FR:OperatingPeriod:1" />
              <DayTypeRef ref="FR:DayType:1:" version="1" />
            </DayTypeAssignment>
          </dayTypeAssignments>)";
    Timetable tt;
    auto const report = Import(doc, tt);
    TEST_EQUAL(report.m_status, ImportReport::Status::Ok, (report.m_detail));
    return std::make_pair(tt.ValidFrom(), tt.ValidTo());
  };
  auto const daysAfter = [](Date date, int32_t days) { return Date::FromDays(date.ToDays() + days); };

  // Without publication date, from the start of the period.
  Date const from{2026, 12, 21};
  TEST_EQUAL(validity("2026-12-21T00:00:00", "<ToDate>2099-12-31T00:00:00</ToDate>", ""),
             std::make_pair(from, daysAfter(from, 399)), ());
  TEST_EQUAL(validity("2026-12-21T00:00:00", "", ""), std::make_pair(from, daysAfter(from, 399)), ());
  TEST_EQUAL(validity("2026-12-21T00:00:00", "<ToDate>2027-03-31T00:00:00</ToDate>", ""),
             std::make_pair(from, Date{2027, 3, 31}), ());

  // Around the publication, however old the start of the period.
  Date const published{2026, 12, 22};
  TEST_EQUAL(validity("2019-01-01T00:00:00", "", "2026-12-22T21:13:05"),
             std::make_pair(Date{2026, 11, 22}, daysAfter(published, 399)), ());
  TEST_EQUAL(validity("2019-01-01T00:00:00", "<ToDate>2099-12-31T00:00:00</ToDate>", "2026-12-22T21:13:05Z"),
             std::make_pair(Date{2026, 11, 22}, daysAfter(published, 399)), ());
  TEST_EQUAL(validity("2026-12-21T00:00:00", "<ToDate>2027-03-31T00:00:00</ToDate>", "2026-12-22T21:13:05"),
             std::make_pair(from, Date{2027, 3, 31}), ());
}

UNIT_TEST(NetexImport_ReferencesAcrossFiles)
{
  Doc line;
  std::string const stopPoints = std::exchange(line.m_stopPoints, {});
  std::string const shared = R"(<?xml version="1.0" encoding="utf-8"?>
<PublicationDelivery version="1.09" xmlns="http://www.netex.org.uk/netex">
  <dataObjects>
    <ServiceFrame id="FR:1:ServiceFrame:shared" version="any">
      <scheduledStopPoints>)" +
                             stopPoints + R"(
      </scheduledStopPoints>
    </ServiceFrame>
  </dataObjects>
</PublicationDelivery>
)";

  Timetable tt;
  MemoryNetexSource alone({{"line.xml", line.Xml()}});
  TEST_EQUAL(ImportNetex(alone, tt).m_status, ImportReport::Status::MissingStops, ());

  MemoryNetexSource src({{"line.xml", line.Xml()}, {"shared.xml", shared}});
  auto const report = ImportNetex(src, tt);
  TestFranceProfile(report, tt);
}

UNIT_TEST(NetexImport_DayOffsetCrossesMidnight)
{
  Doc doc;
  doc.m_journeys = Doc::Journey("J1", "rail", "planned", R"(
        <TimetabledPassingTime>
          <PointInJourneyPatternRef ref="FR:Point::A_P1" />
          <DepartureTime>23:50:00</DepartureTime>
        </TimetabledPassingTime>
        <TimetabledPassingTime>
          <PointInJourneyPatternRef ref="FR:Point::B_P1" />
          <ArrivalTime>00:10:00</ArrivalTime>
          <ArrivalDayOffset>1</ArrivalDayOffset>
        </TimetabledPassingTime>)");
  Timetable tt;
  auto const report = Import(doc, tt);
  TEST_EQUAL(report.m_status, ImportReport::Status::Ok, (report.m_detail));
  auto const & trip = tt.TripsOf(0)[0];
  TEST_EQUAL(trip.m_startSec, 85800, ());
  TEST_EQUAL(tt.Profile(trip.m_profile)[1].m_travelSec, 1200, ());
  TEST_EQUAL(tt.DepartureSec(trip, 1), 87000, ());
}

UNIT_TEST(NetexImport_TimeFormats)
{
  auto const departureSec = [](std::string const & time) -> std::optional<uint32_t>
  {
    Doc doc;
    size_t const pos = doc.m_journeys.find("08:00:00");
    doc.m_journeys.replace(pos, 8, time);
    Timetable tt;
    if (Import(doc, tt).m_status != ImportReport::Status::Ok)
      return std::nullopt;
    return tt.DepartureSec(tt.TripsOf(0)[0], 0);
  };

  uint32_t const eight = 8 * 3600;
  TEST_EQUAL(departureSec("08:00:00"), eight, ());
  TEST_EQUAL(departureSec("08:00:00Z"), eight, ());
  TEST_EQUAL(departureSec("08:00:00+01:00"), eight, ());
  TEST_EQUAL(departureSec("08:00:00-05:00"), eight, ());
  TEST_EQUAL(departureSec("08:00:00.750"), eight, ());
  TEST_EQUAL(departureSec("08:00:00.5+01:00"), eight, ());
  TEST_EQUAL(departureSec("08:00:00."), std::nullopt, ());
  TEST_EQUAL(departureSec("08:00:00.5x"), std::nullopt, ());
  TEST_EQUAL(departureSec("08:00"), std::nullopt, ());
}

UNIT_TEST(NetexImport_KeepsTheOrderOfPassingTimes)
{
  // The second call at Brive reuses the id of the first, as the SNCF export does. The passing times are taken in
  // the order of the document, whatever the order written on their points.
  Doc doc;
  doc.m_journeys = Doc::Journey("J1", "rail", "planned", R"(
        <TimetabledPassingTime>
          <PointInJourneyPatternRef ref="FR:Point::A_P1" />
          <DepartureTime>08:00:00</DepartureTime>
        </TimetabledPassingTime>
        <TimetabledPassingTime>
          <PointInJourneyPatternRef ref="FR:Point::B_P1" />
          <ArrivalTime>10:15:00</ArrivalTime>
          <DepartureTime>10:20:00</DepartureTime>
        </TimetabledPassingTime>
        <TimetabledPassingTime>
          <PointInJourneyPatternRef ref="FR:Point::A_P1" />
          <ArrivalTime>12:30:00</ArrivalTime>
        </TimetabledPassingTime>)");
  doc.m_journeys += R"(
    <ServiceJourneyPattern id="FR:ServiceJourneyPattern::Loop" version="any">
      <pointsInSequence>
        <StopPointInJourneyPattern id="FR:Point::A_P1" version="any" order="3">
          <ScheduledStopPointRef ref="FR:ScheduledStopPoint::A"/>
        </StopPointInJourneyPattern>
      </pointsInSequence>
    </ServiceJourneyPattern>)";
  Timetable tt;
  auto const report = Import(doc, tt);
  TEST_EQUAL(report.m_status, ImportReport::Status::Ok, (report.m_detail));
  TEST_EQUAL(report.m_skippedTrips, 0, ());
  auto const pattern = tt.Pattern(0);
  TEST_EQUAL(pattern.size(), 3, ());
  TEST_EQUAL(pattern[0].m_stop, 0, ());
  TEST_EQUAL(pattern[1].m_stop, 1, ());
  TEST_EQUAL(pattern[2].m_stop, 0, ());
  TEST_EQUAL(tt.DepartureSec(tt.TripsOf(0)[0], 2), 12 * 3600 + 30 * 60, ());
}

UNIT_TEST(NetexImport_ForbiddenBoardingAndAlighting)
{
  auto const pattern = [](std::string const & rulesOfA, std::string const & rulesOfB)
  {
    Doc doc;
    doc.m_points = Doc::PointInPattern("A", 1, rulesOfA) + Doc::PointInPattern("B", 2, rulesOfB);
    Timetable tt;
    auto const report = Import(doc, tt);
    TEST_EQUAL(report.m_status, ImportReport::Status::Ok, (report.m_detail));
    TEST_EQUAL(tt.Pattern(0).size(), 2, ());
    return std::vector<PatternStop>(tt.Pattern(0).begin(), tt.Pattern(0).end());
  };
  using Stops = std::vector<PatternStop>;

  TEST(pattern("<ForAlighting>false</ForAlighting>", "<ForBoarding> false </ForBoarding>") ==
           (Stops{{.m_stop = 0, .m_noPickup = false, .m_noDropOff = true}, {.m_stop = 1, .m_noPickup = true}}),
       ());
  TEST(pattern("<ForAlighting>0</ForAlighting><ForBoarding>0</ForBoarding>",
               "<ForAlighting>true</ForAlighting><ForBoarding>1</ForBoarding>") ==
           (Stops{{.m_stop = 0, .m_noPickup = true, .m_noDropOff = true}, {.m_stop = 1, .m_noPickup = false}}),
       ());
  // Only the point itself: the element has the same name in other places.
  TEST(pattern("<other><ForBoarding>false</ForBoarding></other>", "") ==
           (Stops{{.m_stop = 0, .m_noPickup = false}, {.m_stop = 1, .m_noPickup = false}}),
       ());
}

// A line from A to B and back, whose two calls at A share an id, as in the SNCF export: nobody gets off at the
// first one, nobody gets on at the last one.
Doc LoopWithSharedPointId()
{
  Doc doc;
  doc.m_points = Doc::PointInPattern("A", 1, "<ForAlighting>false</ForAlighting>") + Doc::PointInPattern("B", 2) +
                 Doc::PointInPattern("A", 3, "<ForBoarding>false</ForBoarding>");
  doc.m_journeys = Doc::Journey("J1", "rail", "planned", R"(
        <TimetabledPassingTime>
          <PointInJourneyPatternRef ref="FR:Point::A_P1" />
          <DepartureTime>08:00:00</DepartureTime>
        </TimetabledPassingTime>
        <TimetabledPassingTime>
          <PointInJourneyPatternRef ref="FR:Point::B_P1" />
          <DepartureTime>09:00:00</DepartureTime>
        </TimetabledPassingTime>
        <TimetabledPassingTime>
          <PointInJourneyPatternRef ref="FR:Point::A_P1" />
          <ArrivalTime>10:00:00</ArrivalTime>
        </TimetabledPassingTime>)");
  return doc;
}

void TestLoopRestrictions(Doc const & doc)
{
  Timetable tt;
  auto const report = Import(doc, tt);
  TEST_EQUAL(report.m_status, ImportReport::Status::Ok, (report.m_detail));
  std::vector<PatternStop> const expected = {{.m_stop = 0, .m_noPickup = false, .m_noDropOff = true},
                                             {.m_stop = 1, .m_noPickup = false},
                                             {.m_stop = 0, .m_noPickup = true}};
  TEST(std::ranges::equal(tt.Pattern(0), expected), ());

  auto const card = GetDepartures(tt, {0}, Date{2026, 12, 22}, 7 * 3600);
  TEST_EQUAL(card.m_rows.size(), 1, ());
  TEST_EQUAL(card.m_rows[0].m_departures.size(), 1, ());
  TEST_EQUAL(card.m_rows[0].m_departures[0].m_scheduledSec, 8 * 3600, ());
}

UNIT_TEST(NetexImport_RestrictionsOfCallsSharingAPointId)
{
  Doc doc = LoopWithSharedPointId();
  TestLoopRestrictions(doc);

  // Another pattern with the same points does not change those of the pattern the journey names.
  doc.m_journeys += R"(
    <ServiceJourneyPattern id="FR:ServiceJourneyPattern::P2" version="any">
      <pointsInSequence>)" +
                    Doc::PointInPattern("A", 1, "<ForBoarding>false</ForBoarding>") + Doc::PointInPattern("B", 2) +
                    Doc::PointInPattern("A", 3) + R"(
      </pointsInSequence>
    </ServiceJourneyPattern>)";
  TestLoopRestrictions(doc);
}

UNIT_TEST(NetexImport_RestrictionsWithoutTheNamedPattern)
{
  std::string const ref = R"(<JourneyPatternRef ref="FR:ServiceJourneyPattern::P1" />)";
  for (std::string const replacement : {"", R"(<JourneyPatternRef ref="FR:ServiceJourneyPattern::Unknown" />)",
                                        R"(<JourneyPatternRef ref="FR:ServiceJourneyPattern::Empty" />)"})
  {
    Doc doc = LoopWithSharedPointId();
    doc.m_journeys += R"(<ServiceJourneyPattern id="FR:ServiceJourneyPattern::Empty" version="any"/>)";
    size_t const pos = doc.m_journeys.find(ref);
    TEST_NOT_EQUAL(pos, std::string::npos, ());
    doc.m_journeys.replace(pos, ref.size(), replacement);
    TestLoopRestrictions(doc);
  }
}

UNIT_TEST(NetexImport_CallThatTheNamedPatternLacks)
{
  // The journey calls at A twice, its pattern once. The other pattern has both calls, but is not its own.
  Doc doc = LoopWithSharedPointId();
  std::string const otherPoints = doc.m_points;
  doc.m_points = Doc::PointInPattern("A", 1, "<ForAlighting>false</ForAlighting>") + Doc::PointInPattern("B", 2);
  doc.m_journeys += R"(
    <ServiceJourneyPattern id="FR:ServiceJourneyPattern::P2" version="any">
      <pointsInSequence>)" +
                    otherPoints + R"(
      </pointsInSequence>
    </ServiceJourneyPattern>)";
  Timetable tt;
  auto const report = Import(doc, tt);
  TEST_EQUAL(report.m_status, ImportReport::Status::Ok, (report.m_detail));
  std::vector<PatternStop> const expected = {{.m_stop = 0, .m_noPickup = false, .m_noDropOff = true},
                                             {.m_stop = 1, .m_noPickup = false},
                                             {.m_stop = 0, .m_noPickup = false}};
  TEST(std::ranges::equal(tt.Pattern(0), expected), ());
}

UNIT_TEST(NetexImport_CallWithoutTimeCountsForTheRestrictions)
{
  Doc doc = LoopWithSharedPointId();
  std::string const time = "<DepartureTime>08:00:00</DepartureTime>";
  size_t const pos = doc.m_journeys.find(time);
  TEST_NOT_EQUAL(pos, std::string::npos, ());
  doc.m_journeys.erase(pos, time.size());
  Timetable tt;
  auto const report = Import(doc, tt);
  TEST_EQUAL(report.m_status, ImportReport::Status::Ok, (report.m_detail));
  TEST_EQUAL(report.m_skippedStopTimes, 1, ());
  std::vector<PatternStop> const expected = {{.m_stop = 1, .m_noPickup = false}, {.m_stop = 0, .m_noPickup = true}};
  TEST(std::ranges::equal(tt.Pattern(0), expected), ());
}

UNIT_TEST(NetexImport_SkipsCancelledJourneys)
{
  Doc doc;
  doc.m_journeys += Doc::Journey("J2", "rail", "cancellation", R"(
        <TimetabledPassingTime>
          <PointInJourneyPatternRef ref="FR:Point::A_P1" />
          <DepartureTime>09:00:00</DepartureTime>
        </TimetabledPassingTime>
        <TimetabledPassingTime>
          <PointInJourneyPatternRef ref="FR:Point::B_P1" />
          <ArrivalTime>11:15:00</ArrivalTime>
        </TimetabledPassingTime>)");
  Timetable tt;
  auto const report = Import(doc, tt);
  TEST_EQUAL(report.m_status, ImportReport::Status::Ok, (report.m_detail));
  TEST_EQUAL(report.m_skippedTrips, 1, ());
  TEST_EQUAL(tt.PatternCount(), 1, ());
  TEST_EQUAL(tt.TripsOf(0).size(), 1, ());
  TEST_EQUAL(tt.TripId(tt.TripsOf(0)[0]), "FR:ServiceJourney::J1", ());
}

// The lines that SNCF does not know are of unknown mode, named " -", and all have the code "INCONNU".
UNIT_TEST(NetexImport_PlaceholderNames)
{
  using Names = std::pair<std::string, std::string>;
  auto const names = [](std::string const & mode, std::string const & name, std::string const & code,
                        std::string const & codeOfAnother = "INCONNU")
  {
    Doc doc;
    doc.m_line = "<Line id=\"FR:Line::K\" version=\"any\"><Name>" + name + "</Name><TransportMode>" + mode +
                 "</TransportMode><PublicCode>" + code +
                 "</PublicCode></Line><Line id=\"FR:Line::L\" version=\"any\"><Name> -</Name><TransportMode>unknown" +
                 "</TransportMode><PublicCode>" + codeOfAnother + "</PublicCode></Line>";
    Timetable tt;
    auto const report = Import(doc, tt);
    TEST_EQUAL(report.m_status, ImportReport::Status::Ok, (report.m_detail));
    TEST_EQUAL(tt.Routes().size(), 1, ());
    return Names(tt.Routes()[0].m_shortName, tt.Routes()[0].m_longName);
  };

  TEST_EQUAL(names("unknown", " -", "INCONNU"), Names("", ""), ());
  TEST_EQUAL(names("unknown", "-", "12"), Names("12", ""), ("the only one with this code"));
  TEST_EQUAL(names("rail", "-", "K", "K"), Names("K", ""), ());
  TEST_EQUAL(names("unknown", "Brive - Toulouse", "K"), Names("K", "Brive - Toulouse"), ());
  TEST_EQUAL(names("unknown", "", "K"), Names("K", ""), ("nothing says that it is not known"));
  TEST_EQUAL(names("unknown", "7", "K"), Names("K", "7"), ());
  TEST_EQUAL(names("unknown", "東京", "K"), Names("K", "東京"), ());
}

UNIT_TEST(NetexImport_UnknownLineModeTakesJourneyMode)
{
  auto const routeType = [](std::string const & lineMode, std::string const & journeyMode)
  {
    Doc doc;
    doc.m_line = "<Line id=\"FR:Line::K\" version=\"any\"><TransportMode>" + lineMode +
                 "</TransportMode><PublicCode>K</PublicCode></Line>";
    auto const from = doc.m_journeys.find("rail");
    doc.m_journeys.replace(from, 4, journeyMode);
    Timetable tt;
    auto const report = Import(doc, tt);
    TEST_EQUAL(report.m_status, ImportReport::Status::Ok, (report.m_detail));
    TEST_EQUAL(tt.Routes().size(), 1, ());
    return tt.Routes()[0].m_type;
  };

  TEST_EQUAL(routeType("unknown", "coach"), 200, ());
  // A cancelled journey does not run, so it tells nothing of the line.
  {
    Doc doc;
    doc.m_line = "<Line id=\"FR:Line::K\" version=\"any\"><TransportMode>unknown</TransportMode></Line>";
    doc.m_journeys = Doc::Journey("J0", "coach", "cancellation", "") + doc.m_journeys;
    Timetable tt;
    auto const report = Import(doc, tt);
    TEST_EQUAL(report.m_status, ImportReport::Status::Ok, (report.m_detail));
    TEST_EQUAL(tt.Routes()[0].m_type, 2, ());
  }
  // A line that states its mode keeps it.
  TEST_EQUAL(routeType("rail", "coach"), 2, ());
  TEST_EQUAL(routeType("unknown", "unknown"), 3, ());

  TEST_EQUAL(routeType("coach", "rail"), 200, ());
  TEST_EQUAL(routeType("bus", "rail"), 3, ());
  TEST_EQUAL(routeType("tram", "rail"), 0, ());
  TEST_EQUAL(routeType("metro", "rail"), 1, ());
  TEST_EQUAL(routeType("rail", "bus"), 2, ());
  TEST_EQUAL(routeType("water", "rail"), 4, ());
  TEST_EQUAL(routeType("cableway", "rail"), 6, ());
  TEST_EQUAL(routeType("telecabin", "rail"), 6, ());
  TEST_EQUAL(routeType("funicular", "rail"), 7, ());
  TEST_EQUAL(routeType("air", "rail"), 1100, ());
  TEST_EQUAL(routeType("taxi", "rail"), 3, ());
}

UNIT_TEST(NetexImport_StopPositionFromStopPlace)
{
  Doc doc;
  doc.m_stopPoints = StopPointWithoutLocation("A", "<Name>Brive point</Name>") + StopPointWithoutLocation("B", "");
  doc.m_stopPlaces = StopPlace("a", "Brive-la-Gaillarde", "1.5", "45.1") + StopPlace("b", "Toulouse", "1.4", "43.6");
  doc.m_assignments = Assignment("A", "a") + Assignment("B", "b");
  Timetable tt;
  auto const report = Import(doc, tt);
  TEST_EQUAL(report.m_status, ImportReport::Status::Ok, (report.m_detail));
  TEST_EQUAL(tt.StopCount(), 2, ());
  TEST_EQUAL(tt.StopName(0), "Brive point", ());
  TEST_ALMOST_EQUAL_ABS(tt.StopPos(0).m_lat, 45.1, 1e-9, ());
  TEST_ALMOST_EQUAL_ABS(tt.StopPos(0).m_lon, 1.5, 1e-9, ());
  TEST_EQUAL(tt.StopName(1), "Toulouse", ());
  TEST_ALMOST_EQUAL_ABS(tt.StopPos(1).m_lat, 43.6, 1e-9, ());
  TEST_ALMOST_EQUAL_ABS(tt.StopPos(1).m_lon, 1.4, 1e-9, ());
}

UNIT_TEST(NetexImport_TimezoneFromStopPlaceLocale)
{
  Doc doc;
  doc.m_stopPlaces = StopPlace("a", "Brive-la-Gaillarde", "1.5", "45.1");
  Timetable tt;
  auto const report = Import(doc, tt);
  TEST_EQUAL(report.m_status, ImportReport::Status::Ok, (report.m_detail));
  TEST_EQUAL(tt.Timezone(), "CET", ());
  TEST_EQUAL(tt.AgencyName(), "SNCF VOYAGEURS", ());
}

UNIT_TEST(NetexImport_MissingStops)
{
  Doc doc;
  doc.m_stopPoints = StopPointWithoutLocation("A", "<Name>Brive</Name>") + StopPointWithoutLocation("B", "");
  // A stop place that no assignment ties to a stop point positions nothing.
  doc.m_stopPlaces = StopPlace("a", "Brive-la-Gaillarde", "1.5", "45.1");
  Timetable tt;
  auto report = Import(doc, tt);
  TEST_EQUAL(report.m_status, ImportReport::Status::MissingStops, ());
  TEST_EQUAL(report.m_detail, "FR:ScheduledStopPoint::A", ());
  TEST_EQUAL(tt.StopCount(), 0, ());

  doc.m_assignments = Assignment("A", "a");
  report = Import(doc, tt);
  TEST_EQUAL(report.m_status, ImportReport::Status::MissingStops, ());
  TEST_EQUAL(report.m_detail, "FR:ScheduledStopPoint::B", ());
}

UNIT_TEST(NetexImport_InvalidXml)
{
  Timetable tt;
  TEST_EQUAL(Import(Doc(), tt).m_status, ImportReport::Status::Ok, ());

  std::string const xml = Doc().Xml();
  // Cut after the journeys, so that everything a timetable needs was read before the error.
  size_t const cut = xml.find("</vehicleJourneys>");
  TEST_NOT_EQUAL(cut, std::string::npos, ());
  MemoryNetexSource truncated({{"export.xml", xml.substr(0, cut)}});
  auto const report = ImportNetex(truncated, tt);
  TEST_EQUAL(report.m_status, ImportReport::Status::InvalidXml, ());
  TEST(report.m_detail.starts_with("export.xml: XML parse error at line "), (report.m_detail));
  TEST_EQUAL(tt.StopCount(), 2, ());
  TEST_EQUAL(tt.PatternCount(), 1, ());

  // A broken file fails the archive, wherever it stands in it.
  MemoryNetexSource brokenSecond({{"export.xml", xml}, {"more.xml", "<PublicationDelivery><dataObjects>"}});
  auto const secondReport = ImportNetex(brokenSecond, tt);
  TEST_EQUAL(secondReport.m_status, ImportReport::Status::InvalidXml, ());
  TEST(secondReport.m_detail.starts_with("more.xml: "), (secondReport.m_detail));
}

UNIT_TEST(NetexImport_StopsReadingAtTheFirstError)
{
  class BlockSource : public NetexSource
  {
  public:
    std::vector<std::string> XmlFiles() override { return {"export.xml"}; }
    void Read(std::string const &, std::function<void(char const *, size_t)> const & onBlock) override
    {
      for (std::string const block : {"<PublicationDelivery></Mismatched>", "<more/>", "<more/>"})
      {
        ++m_sent;
        onBlock(block.data(), block.size());
      }
    }

    size_t m_sent = 0;
  };

  BlockSource src;
  Timetable tt;
  auto const report = ImportNetex(src, tt);
  TEST_EQUAL(report.m_status, ImportReport::Status::InvalidXml, ());
  TEST(report.m_detail.starts_with("export.xml: XML parse error at line "), (report.m_detail));
  TEST_EQUAL(src.m_sent, 1, ());
}

UNIT_TEST(NetexImport_NoXml)
{
  Timetable tt;
  TEST_EQUAL(Import(Doc(), tt).m_status, ImportReport::Status::Ok, ());

  MemoryNetexSource noXml({});
  auto const report = ImportNetex(noXml, tt);
  TEST_EQUAL(report.m_status, ImportReport::Status::MissingFile, ());
  TEST_EQUAL(report.m_detail, "*.xml", ());
  TEST_EQUAL(tt.StopCount(), 2, ());
}

UNIT_TEST(NetexImport_NoTrips)
{
  Timetable tt;
  Doc doc;
  doc.m_journeys.clear();
  TEST_EQUAL(Import(doc, tt).m_status, ImportReport::Status::NoTrips, ());
}

UNIT_TEST(NetexImport_ZipReadsXmlMembers)
{
  auto const & platform = GetPlatform();
  std::vector<std::string> const names = {"export.XML", "readme.txt"};
  std::vector<std::string> const contents = {Doc().Xml(), "Not a timetable."};
  std::vector<std::string> paths;
  for (size_t i = 0; i < names.size(); ++i)
  {
    paths.push_back(platform.TmpPathForFile("netex_importer_tests_" + names[i]));
    FileWriter(paths.back()).Write(contents[i].data(), contents[i].size());
  }
  std::string const zipPath = platform.TmpPathForFile("netex_importer_tests.zip");
  SCOPE_GUARD(removeZip, [&zipPath] { base::DeleteFileX(zipPath); });
  TEST(CreateZipFromFiles(paths, names, zipPath), ());
  for (auto const & path : paths)
    TEST(base::DeleteFileX(path), (path));

  ZipNetexSource src(zipPath);
  TEST_EQUAL(src.XmlFiles(), std::vector<std::string>{"export.XML"}, ());
  Timetable tt;
  auto const report = ImportNetex(src, tt);
  TEST_EQUAL(report.m_status, ImportReport::Status::Ok, (report.m_detail));
  TEST_EQUAL(tt.StopCount(), 2, ());
}
}  // namespace netex_importer_tests

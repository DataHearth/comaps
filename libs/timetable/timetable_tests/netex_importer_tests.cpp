#include "testing/testing.hpp"

#include "timetable/netex_importer.hpp"

#include "platform/platform.hpp"

#include "coding/file_writer.hpp"
#include "coding/internal/file_data.hpp"
#include "coding/zip_creator.hpp"

#include "base/scope_guard.hpp"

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

  std::string Xml() const
  {
    return R"(<?xml version="1.0" encoding="utf-8"?>
<PublicationDelivery version="1.09" xmlns="http://www.netex.org.uk/netex">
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
            <ServiceJourneyPattern id="FR:ServiceJourneyPattern::P1" version="any">
              <DestinationDisplayRef ref="FR:DestinationDisplay::1"/>
              <pointsInSequence>
                <StopPointInJourneyPattern id="FR:Point::A_P1" version="any" order="1">
                  <ScheduledStopPointRef ref="FR:ScheduledStopPoint::A"/>
                </StopPointInJourneyPattern>
                <StopPointInJourneyPattern id="FR:Point::B_P1" version="any" order="2">
                  <ScheduledStopPointRef ref="FR:ScheduledStopPoint::B"/>
                </StopPointInJourneyPattern>
              </pointsInSequence>
            </ServiceJourneyPattern>
          </journeyPatterns>
        </ServiceFrame>
        <ServiceCalendarFrame id="FR:1:ServiceCalendarFrame:1" version="any">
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
          </dayTypeAssignments>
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

UNIT_TEST(NetexImport_FranceProfile)
{
  Timetable tt;
  auto const report = Import(Doc(), tt);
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

UNIT_TEST(NetexImport_KeepsTheOrderOfPassingTimes)
{
  // The second call at Brive reuses the id of the first, as the SNCF export does: the later definition of the
  // point, with its order, replaces the earlier one.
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

UNIT_TEST(NetexImport_Errors)
{
  Timetable tt;
  MemoryNetexSource truncated({{"export.xml", Doc().Xml().substr(0, 900)}});
  auto report = ImportNetex(truncated, tt);
  TEST_EQUAL(report.m_status, ImportReport::Status::InvalidXml, ());
  TEST(report.m_detail.starts_with("export.xml"), (report.m_detail));
  TEST_EQUAL(tt.StopCount(), 0, ());

  MemoryNetexSource noXml({});
  report = ImportNetex(noXml, tt);
  TEST_EQUAL(report.m_status, ImportReport::Status::MissingFile, ());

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

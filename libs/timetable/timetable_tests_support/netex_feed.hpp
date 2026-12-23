#pragma once

#include <string>

namespace timetable
{
namespace tests_support
{
// French profile: one rail journey from A to B at 08:00, every day from 2026-12-20 to 2026-12-26.
inline std::string MiniNetex()
{
  return R"(<?xml version="1.0" encoding="utf-8"?>
<PublicationDelivery version="1.09" xmlns="http://www.netex.org.uk/netex">
  <dataObjects>
    <CompositeFrame id="FR:1:CompositeFrame:1" version="any">
      <frames>
        <ResourceFrame id="FR:1:ResourceFrame:1" version="any">
          <organisations>
            <Operator id="FR:Operator::1" version="any">
              <Name>Mini Rail</Name>
            </Operator>
          </organisations>
        </ResourceFrame>
        <ServiceFrame id="FR:1:ServiceFrame:1" version="any">
          <lines>
            <Line id="FR:Line::K" version="any">
              <Name>A - B</Name>
              <TransportMode>rail</TransportMode>
              <PublicCode>K</PublicCode>
            </Line>
          </lines>
          <scheduledStopPoints>
            <ScheduledStopPoint id="FR:ScheduledStopPoint::A" version="1">
              <Name>A</Name>
              <Location>
                <Longitude>1.440</Longitude>
                <Latitude>43.600</Latitude>
              </Location>
            </ScheduledStopPoint>
            <ScheduledStopPoint id="FR:ScheduledStopPoint::B" version="1">
              <Name>B</Name>
              <Location>
                <Longitude>1.445</Longitude>
                <Latitude>43.605</Latitude>
              </Location>
            </ScheduledStopPoint>
          </scheduledStopPoints>
          <journeyPatterns>
            <ServiceJourneyPattern id="FR:ServiceJourneyPattern::P1" version="any">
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
              <FromDate>2026-12-20T00:00:00</FromDate>
              <ToDate>2026-12-26T23:59:59</ToDate>
              <ValidDayBits>1111111</ValidDayBits>
            </UicOperatingPeriod>
          </operatingPeriods>
          <dayTypeAssignments>
            <DayTypeAssignment id="FR:DayTypeAssignment:1" version="any" order="1">
              <OperatingPeriodRef ref="FR:OperatingPeriod:1"/>
              <DayTypeRef ref="FR:DayType:1:"/>
            </DayTypeAssignment>
          </dayTypeAssignments>
        </ServiceCalendarFrame>
        <TimetableFrame id="FR:1:TimetableFrame:1" version="any">
          <vehicleJourneys>
            <ServiceJourney id="FR:ServiceJourney::J1" version="any">
              <TransportMode>rail</TransportMode>
              <dayTypes>
                <DayTypeRef ref="FR:DayType:1:"/>
              </dayTypes>
              <JourneyPatternRef ref="FR:ServiceJourneyPattern::P1"/>
              <LineRef ref="FR:Line::K"/>
              <passingTimes>
                <TimetabledPassingTime>
                  <PointInJourneyPatternRef ref="FR:Point::A_P1"/>
                  <DepartureTime>08:00:00</DepartureTime>
                </TimetabledPassingTime>
                <TimetabledPassingTime>
                  <PointInJourneyPatternRef ref="FR:Point::B_P1"/>
                  <ArrivalTime>08:05:00</ArrivalTime>
                </TimetabledPassingTime>
              </passingTimes>
            </ServiceJourney>
          </vehicleJourneys>
        </TimetableFrame>
      </frames>
    </CompositeFrame>
  </dataObjects>
</PublicationDelivery>
)";
}
}  // namespace tests_support
}  // namespace timetable

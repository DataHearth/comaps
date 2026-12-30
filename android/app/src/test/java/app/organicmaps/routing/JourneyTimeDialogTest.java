package app.organicmaps.routing;

import static org.junit.Assert.assertEquals;

import java.time.Instant;
import java.time.LocalDate;
import java.time.ZoneId;
import org.junit.Test;

public class JourneyTimeDialogTest
{
  private static final ZoneId PARIS = ZoneId.of("Europe/Paris");
  private static final LocalDate TODAY = LocalDate.of(2026, 12, 28);

  private static String utc(LocalDate day, int hour, int minute, ZoneId zone)
  {
    return Instant.ofEpochSecond(JourneyTimeDialog.toUtcSec(day, hour, minute, zone)).toString();
  }

  @Test
  public void daysEndWithTheLastTimetable()
  {
    final LocalDate spring = LocalDate.of(2027, 3, 31);
    assertEquals(spring, JourneyTimeDialog.lastDay((int) spring.toEpochDay(), TODAY));
    assertEquals(TODAY, JourneyTimeDialog.lastDay((int) TODAY.toEpochDay(), TODAY));
  }

  @Test
  public void todayIsAlwaysOffered()
  {
    assertEquals(TODAY, JourneyTimeDialog.lastDay((int) TODAY.minusDays(1).toEpochDay(), TODAY));
    assertEquals(TODAY, JourneyTimeDialog.lastDay(0, TODAY));
  }

  @Test
  public void timeInTheZoneOfThePhone()
  {
    assertEquals("2026-12-29T08:00:00Z", utc(TODAY.plusDays(1), 9, 0, PARIS));
    assertEquals("2026-12-29T14:05:00Z", utc(TODAY.plusDays(1), 9, 5, ZoneId.of("America/New_York")));
    assertEquals("2026-12-28T10:15:00Z", utc(TODAY.plusDays(1), 0, 15, ZoneId.of("Pacific/Kiritimati")));
    assertEquals("2026-07-14T07:00:00Z", utc(LocalDate.of(2026, 7, 14), 9, 0, PARIS));
  }

  @Test
  public void hourSkippedByTheClocks()
  {
    final LocalDate spring = LocalDate.of(2027, 3, 28);
    assertEquals("2027-03-28T00:59:00Z", utc(spring, 1, 59, PARIS));
    // 03:30, as the clocks show then.
    assertEquals("2027-03-28T01:30:00Z", utc(spring, 2, 30, PARIS));
    assertEquals("2027-03-28T01:00:00Z", utc(spring, 3, 0, PARIS));
  }

  @Test
  public void hourThatComesTwice()
  {
    final LocalDate autumn = LocalDate.of(2026, 10, 25);
    assertEquals("2026-10-25T00:30:00Z", utc(autumn, 2, 30, PARIS));
    assertEquals("2026-10-25T02:00:00Z", utc(autumn, 3, 0, PARIS));
  }

  @Test
  public void midnightThatDoesNotExist()
  {
    // Clocks go from 24:00 to 01:00.
    assertEquals("2026-04-23T22:00:00Z", utc(LocalDate.of(2026, 4, 24), 0, 0, ZoneId.of("Africa/Cairo")));
  }
}

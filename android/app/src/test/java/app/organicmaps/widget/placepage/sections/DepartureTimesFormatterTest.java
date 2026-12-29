package app.organicmaps.widget.placepage.sections;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;

import app.organicmaps.sdk.transit.StopBoard;
import java.text.DateFormat;
import java.text.SimpleDateFormat;
import java.util.ArrayList;
import java.util.List;
import java.util.Locale;
import java.util.TimeZone;
import org.junit.Before;
import org.junit.Test;

public class DepartureTimesFormatterTest
{
  // 2026-12-20 00:00 UTC.
  private static final long NOW = 1797724800L;

  private DateFormat mClock;

  @Before
  public void setUp()
  {
    mClock = new SimpleDateFormat("HH:mm", Locale.ROOT);
    mClock.setTimeZone(TimeZone.getTimeZone("UTC"));
  }

  private static StopBoard.Departure scheduled(long utc)
  {
    return new StopBoard.Departure(utc, utc, false, false);
  }

  private static StopBoard.Departure estimated(long utc, long scheduledUtc)
  {
    return new StopBoard.Departure(utc, scheduledUtc, true, false);
  }

  private static StopBoard.Departure cancelled(long scheduledUtc)
  {
    return new StopBoard.Departure(scheduledUtc, scheduledUtc, true, true);
  }

  private List<DepartureTimesFormatter.Piece> pieces(boolean nextDay, StopBoard.Departure... departures)
  {
    return DepartureTimesFormatter.pieces(departures, NOW, nextDay, "min", "Tomorrow", mClock);
  }

  private String format(boolean nextDay, StopBoard.Departure... departures)
  {
    final List<String> texts = new ArrayList<>();
    for (DepartureTimesFormatter.Piece piece : pieces(nextDay, departures))
      texts.add(piece.text());
    return String.join(" · ", texts);
  }

  @Test
  public void minutesWithinTheHour()
  {
    assertEquals("2 min · 9 · 16 min", format(false, scheduled(NOW + 120), scheduled(NOW + 540), scheduled(NOW + 960)));
  }

  @Test
  public void clockFromOneHour()
  {
    assertEquals("9 min · 01:15", format(false, scheduled(NOW + 540), scheduled(NOW + 4500)));
  }

  @Test
  public void nextDayShowsClockOnly()
  {
    assertEquals("Tomorrow 06:12", format(true, scheduled(NOW + 22320)));
  }

  @Test
  public void nextDayWithoutLabelHasNoPrefix()
  {
    final StringBuilder text = new StringBuilder();
    for (DepartureTimesFormatter.Piece piece : DepartureTimesFormatter.pieces(
             new StopBoard.Departure[] {scheduled(NOW + 22320)}, NOW, true, "min", "", mClock))
      text.append(piece.text());
    assertEquals("06:12", text.toString());
  }

  @Test
  public void pastDepartureIsOmitted()
  {
    assertEquals("5 min", format(false, scheduled(NOW - 30), scheduled(NOW + 300)));
  }

  @Test
  public void realtimeDepartureShowsItsDelay()
  {
    final List<DepartureTimesFormatter.Piece> result =
        pieces(false, estimated(NOW + 120, NOW + 60), scheduled(NOW + 360), scheduled(NOW + 600));
    assertEquals(3, result.size());
    assertEquals("2 min (+1)", result.get(0).text());
    assertEquals("6", result.get(1).text());
    assertEquals("10 min", result.get(2).text());
    assertTrue(result.get(0).realtime());
    assertFalse(result.get(1).realtime());
    assertFalse(result.get(2).realtime());
    for (DepartureTimesFormatter.Piece piece : result)
      assertFalse(piece.cancelled());
  }

  @Test
  public void deviationUnderHalfAMinuteIsHidden()
  {
    final List<DepartureTimesFormatter.Piece> result = pieces(false, estimated(NOW + 120, NOW + 100));
    assertEquals("2 min", result.get(0).text());
    assertTrue(result.get(0).realtime());
  }

  @Test
  public void earlyDepartureShowsAMinus()
  {
    assertEquals("3 min (\u22122) · 9 min", format(false, estimated(NOW + 180, NOW + 300), scheduled(NOW + 540)));
  }

  @Test
  public void realtimeClockTimeShowsItsDelay()
  {
    assertEquals("01:18 (+3)", format(false, estimated(NOW + 4680, NOW + 4500)));
  }

  @Test
  public void cancelledDepartureShowsItsScheduledTime()
  {
    final List<DepartureTimesFormatter.Piece> result = pieces(false, cancelled(NOW + 300), scheduled(NOW + 540));
    assertEquals("5 min", result.get(0).text());
    assertTrue(result.get(0).cancelled());
    assertEquals("9 min", result.get(1).text());
    assertFalse(result.get(1).cancelled());
  }

  @Test
  public void cancelledDepartureNeverShowsADeviation()
  {
    final StopBoard.Departure departure = new StopBoard.Departure(NOW + 4500, NOW + 4500, true, true);
    final List<DepartureTimesFormatter.Piece> result = pieces(false, departure);
    assertEquals("01:15", result.get(0).text());
    assertTrue(result.get(0).cancelled());
  }

  private String spoken(StopBoard.Departure... departures)
  {
    return DepartureTimesFormatter.spoken("L1", "Lully", pieces(false, departures), "then ^1", "Real time",
                                          "Cancelled");
  }

  @Test
  public void spokenRow()
  {
    assertEquals("L1, Lully, 2 min, then 9, 16 min",
                 spoken(scheduled(NOW + 120), scheduled(NOW + 540), scheduled(NOW + 960)));
    assertEquals("L1, Lully, 2 min", spoken(scheduled(NOW + 120)));
    assertEquals("L1, Lully", spoken());
    assertEquals("L1, 2 min", DepartureTimesFormatter.spoken("L1", "", pieces(false, scheduled(NOW + 120)), "then ^1",
                                                             "Real time", "Cancelled"));
  }

  // What the eye gets from a mark, a color and a strikethrough.
  @Test
  public void spokenRowTellsWhatIsRealtimeOrCancelled()
  {
    assertEquals("L1, Lully, 3 min (+1) Real time, then 9, 16 min",
                 spoken(estimated(NOW + 180, NOW + 120), scheduled(NOW + 540), scheduled(NOW + 960)));
    assertEquals("L1, Lully, 2 min Cancelled, then 9, 16 min Real time",
                 spoken(cancelled(NOW + 120), estimated(NOW + 540, NOW + 540), estimated(NOW + 960, NOW + 960)));
    assertEquals("L1, Lully, 2 min, then 9 Cancelled, 16 min",
                 spoken(scheduled(NOW + 120), cancelled(NOW + 540), scheduled(NOW + 960)));
  }
}

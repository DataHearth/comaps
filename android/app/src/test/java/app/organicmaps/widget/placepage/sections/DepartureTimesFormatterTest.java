package app.organicmaps.widget.placepage.sections;

import static org.junit.Assert.assertEquals;

import java.text.DateFormat;
import java.text.SimpleDateFormat;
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

  private String format(long[] departures, boolean nextDay)
  {
    return DepartureTimesFormatter.format(departures, NOW, nextDay, "min", "Tomorrow", mClock);
  }

  @Test
  public void minutesWithinTheHour()
  {
    assertEquals("2 · 9 · 16 min", format(new long[] {NOW + 120, NOW + 540, NOW + 960}, false));
  }

  @Test
  public void clockFromOneHour()
  {
    assertEquals("9 min · 01:15", format(new long[] {NOW + 540, NOW + 4500}, false));
  }

  @Test
  public void nextDayShowsClockOnly()
  {
    assertEquals("Tomorrow 06:12", format(new long[] {NOW + 22320}, true));
  }

  @Test
  public void pastDepartureIsOmitted()
  {
    assertEquals("5 min", format(new long[] {NOW - 30, NOW + 300}, false));
  }
}

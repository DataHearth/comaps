package app.organicmaps.widget.placepage.sections;

import androidx.annotation.NonNull;
import java.text.DateFormat;
import java.util.ArrayList;
import java.util.List;
import java.util.concurrent.TimeUnit;

/// Text of the departures of a place page transit row: "2 · 9 min · 14:05", "Tomorrow 06:12".
final class DepartureTimesFormatter
{
  private static final String SEPARATOR = " · ";
  private static final long MINUTES_UNTIL_SEC = TimeUnit.HOURS.toSeconds(1);

  private DepartureTimesFormatter() {}

  @NonNull
  static String format(@NonNull long[] departuresUtcSec, long nowUtcSec, boolean nextDay, @NonNull String minutesUnit,
                       @NonNull String tomorrow, @NonNull DateFormat clock)
  {
    final List<String> minutes = new ArrayList<>();
    final List<String> clockTimes = new ArrayList<>();
    for (long departure : departuresUtcSec)
    {
      final long waitSec = departure - nowUtcSec;
      if (waitSec < 0)
        continue;
      if (!nextDay && waitSec < MINUTES_UNTIL_SEC)
        minutes.add(String.valueOf(TimeUnit.SECONDS.toMinutes(waitSec)));
      else
        clockTimes.add(clock.format(TimeUnit.SECONDS.toMillis(departure)));
    }

    final List<String> parts = new ArrayList<>();
    if (!minutes.isEmpty())
      parts.add(String.join(SEPARATOR, minutes) + " " + minutesUnit);
    parts.addAll(clockTimes);
    final String times = String.join(SEPARATOR, parts);
    return nextDay ? tomorrow + " " + times : times;
  }
}

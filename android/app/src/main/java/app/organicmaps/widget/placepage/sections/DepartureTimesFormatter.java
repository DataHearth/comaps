package app.organicmaps.widget.placepage.sections;

import androidx.annotation.NonNull;
import app.organicmaps.sdk.transit.StopBoard;
import java.text.DateFormat;
import java.util.ArrayList;
import java.util.List;
import java.util.concurrent.TimeUnit;

/// Departures of a place page transit row: "2 min (+1)", "9 min", "14:05"; "Tomorrow 06:12". The row shows the first
/// as the next departure and the others after it.
public final class DepartureTimesFormatter
{
  private static final long MINUTES_UNTIL_SEC = TimeUnit.HOURS.toSeconds(1);
  private static final char MINUS = '\u2212';

  record Piece(@NonNull String text, boolean realtime, boolean cancelled) {}

  private DepartureTimesFormatter() {}

  @NonNull
  static List<Piece> pieces(@NonNull StopBoard.Departure[] departures, long nowUtcSec, boolean nextDay,
                            @NonNull String minutesUnit, @NonNull String tomorrow, @NonNull DateFormat clock)
  {
    final List<StopBoard.Departure> upcoming = new ArrayList<>();
    for (StopBoard.Departure departure : departures)
    {
      if (shownTimeUtc(departure) >= nowUtcSec)
        upcoming.add(departure);
    }

    // The unit goes on the first wait, read alone as the next departure, and on the last one, closing the list.
    int firstInMinutes = -1;
    int lastInMinutes = -1;
    for (int i = 0; i < upcoming.size(); ++i)
    {
      if (inMinutes(upcoming.get(i), nowUtcSec, nextDay))
      {
        if (firstInMinutes < 0)
          firstInMinutes = i;
        lastInMinutes = i;
      }
    }

    final List<Piece> pieces = new ArrayList<>();
    for (int i = 0; i < upcoming.size(); ++i)
    {
      final StopBoard.Departure departure = upcoming.get(i);
      final long timeUtc = shownTimeUtc(departure);
      String text = inMinutes(departure, nowUtcSec, nextDay)
                      ? String.valueOf(TimeUnit.SECONDS.toMinutes(timeUtc - nowUtcSec))
                      : clock.format(TimeUnit.SECONDS.toMillis(timeUtc));
      if (i == firstInMinutes || i == lastInMinutes)
        text += " " + minutesUnit;
      if (departure.realtime() && !departure.cancelled())
        text += deviation(departure.timeUtc() - departure.scheduledUtc());
      if (i == 0 && nextDay && !tomorrow.isEmpty())
        text = tomorrow + " " + text;
      pieces.add(new Piece(text, departure.realtime(), departure.cancelled()));
    }
    return pieces;
  }

  /// The row for a screen reader: "L1, Lully, 3 min (+1) Real time, then 9 Cancelled, 16 min". later is the text before
  /// the departures that follow the first, with ^1 in their place.
  @NonNull
  static String spoken(@NonNull String route, @NonNull String headsign, @NonNull List<Piece> pieces,
                       @NonNull String later, @NonNull String realtime, @NonNull String cancelled)
  {
    final StringBuilder spoken = new StringBuilder(route);
    if (!headsign.isEmpty())
      spoken.append(", ").append(headsign);
    if (!pieces.isEmpty())
      spoken.append(", ").append(spoken(pieces.subList(0, 1), realtime, cancelled));
    if (pieces.size() > 1)
      spoken.append(", ").append(later.replace("^1", spoken(pieces.subList(1, pieces.size()), realtime, cancelled)));
    return spoken.toString();
  }

  // As on the screen, the departures share one mark of real time.
  @NonNull
  private static String spoken(@NonNull List<Piece> pieces, @NonNull String realtime, @NonNull String cancelled)
  {
    final StringBuilder spoken = new StringBuilder();
    boolean isRealtime = false;
    for (Piece piece : pieces)
    {
      if (spoken.length() > 0)
        spoken.append(", ");
      spoken.append(piece.text());
      if (piece.cancelled())
        spoken.append(' ').append(cancelled);
      else if (piece.realtime())
        isRealtime = true;
    }
    if (isRealtime)
      spoken.append(' ').append(realtime);
    return spoken.toString();
  }

  private static long shownTimeUtc(@NonNull StopBoard.Departure departure)
  {
    return departure.cancelled() ? departure.scheduledUtc() : departure.timeUtc();
  }

  private static boolean inMinutes(@NonNull StopBoard.Departure departure, long nowUtcSec, boolean nextDay)
  {
    return !nextDay && shownTimeUtc(departure) - nowUtcSec < MINUTES_UNTIL_SEC;
  }

  /// " (+2)" or " (−2)" minutes from the schedule; nothing under half a minute.
  @NonNull
  public static String deviation(long deviationSec)
  {
    final long minutes = Math.round(deviationSec / 60.0);
    if (minutes == 0)
      return "";
    return minutes > 0 ? " (+" + minutes + ")" : " (" + MINUS + -minutes + ")";
  }
}

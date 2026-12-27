package app.organicmaps.routing;

import androidx.annotation.NonNull;
import androidx.annotation.Nullable;
import app.organicmaps.sdk.transit.JourneysView;
import app.organicmaps.sdk.transit.TransitJourneys;
import app.organicmaps.widget.placepage.sections.DepartureTimesFormatter;
import java.text.DateFormat;
import java.util.ArrayList;
import java.util.Calendar;
import java.util.Date;
import java.util.List;
import java.util.Locale;
import java.util.concurrent.TimeUnit;

/// Texts of the journeys: "14:07 → 14:41", "34 min", "walk 4 · [B] 14:12 ● · [41] ~14:27". Days are those of the time
/// zone of the clock.
final class JourneyFormatter
{
  private static final long NONE_BEFORE_SEC = TimeUnit.HOURS.toSeconds(2);

  /// Formats where the text goes on: walk with a number of minutes, noneBefore with a time, spoken with the departure,
  /// the arrival and the duration.
  record Texts(@NonNull String minute, @NonNull String hour, @NonNull String tomorrow, @NonNull String walk,
               @NonNull String noneBefore, @NonNull String realtime, @NonNull String spoken)
  {}

  sealed interface Piece permits WalkPiece, RidePiece {}

  record WalkPiece(@NonNull String text) implements Piece {}

  record RidePiece(@NonNull String line, int color, int textColor, @NonNull String time, boolean realtime)
      implements Piece
  {}

  record Row(@NonNull String ends, @NonNull String duration, @NonNull List<Piece> pieces, @NonNull String spoken) {}

  @NonNull
  private final Texts mTexts;
  @NonNull
  private final DateFormat mClock;
  @NonNull
  private final DateFormat mDay;
  @NonNull
  private final String mArrow;

  JourneyFormatter(@NonNull Texts texts, @NonNull DateFormat clock, @NonNull DateFormat day, boolean rightToLeft)
  {
    mTexts = texts;
    mClock = clock;
    mDay = day;
    // Arrows are not mirrored with the text around them.
    mArrow = rightToLeft ? " \u2190 " : " \u2192 ";
  }

  @NonNull
  Row row(@NonNull JourneysView.Journey journey, long nowUtcSec)
  {
    final String departure = time(journey.departureUtc(), nowUtcSec);
    final String arrival = clock(journey.arrivalUtc());
    // Between the times as they are shown, without their seconds.
    final String duration =
        duration(TimeUnit.SECONDS.toMinutes(journey.arrivalUtc()) - TimeUnit.SECONDS.toMinutes(journey.departureUtc()));

    final List<Piece> pieces = new ArrayList<>();
    final StringBuilder spoken =
        new StringBuilder(String.format(Locale.ROOT, mTexts.spoken(), departure, arrival, duration));
    for (JourneysView.Step step : journey.steps())
    {
      if (step instanceof JourneysView.Walk walk && walk.minutes() > 0)
      {
        final String text = String.format(Locale.ROOT, mTexts.walk(), (walk.estimated() ? "~" : "") + walk.minutes());
        pieces.add(new WalkPiece(text));
        spoken.append(", ").append(text).append(' ').append(mTexts.minute());
      }
      else if (step instanceof JourneysView.Ride ride)
      {
        final String line = ride.shortName().isEmpty() ? ride.longName() : ride.shortName();
        final String time = departure(ride);
        pieces.add(new RidePiece(line, ride.color(), ride.textColor(), time, ride.realtime()));
        spoken.append(", ").append(line).append(' ').append(time);
        if (ride.realtime())
          spoken.append(' ').append(mTexts.realtime());
      }
    }
    return new Row(departure + mArrow + arrival, duration, pieces, spoken.toString());
  }

  @NonNull
  String duration(@NonNull JourneysView.Walk walk)
  {
    return duration(Math.max(walk.minutes(), 1));
  }

  /// Null when a journey leaves soon enough after the time that the user asked for.
  @Nullable
  String noneBefore(@NonNull JourneysView view, long nowUtcSec)
  {
    if (view.timeKind == TransitJourneys.KIND_ARRIVE || view.journeys.length == 0)
      return null;
    final long firstUtc = view.journeys[0].departureUtc();
    if (firstUtc - view.timeUtc <= NONE_BEFORE_SEC)
      return null;
    final String first = time(firstUtc, nowUtcSec);
    return String.format(Locale.ROOT, mTexts.noneBefore(),
                         first.substring(0, 1).toLowerCase(Locale.getDefault()) + first.substring(1));
  }

  /// "16:40", "Tomorrow 06:12", "Wed 30 Dec 06:12".
  @NonNull
  String time(long utcSec, long nowUtcSec)
  {
    final Calendar day = calendar(nowUtcSec);
    if (isSameDay(day, utcSec))
      return clock(utcSec);
    day.add(Calendar.DAY_OF_MONTH, 1);
    final String name =
        isSameDay(day, utcSec) ? mTexts.tomorrow() : mDay.format(new Date(TimeUnit.SECONDS.toMillis(utcSec)));
    return name + " " + clock(utcSec);
  }

  private boolean isSameDay(@NonNull Calendar day, long utcSec)
  {
    final Calendar other = calendar(utcSec);
    return day.get(Calendar.YEAR) == other.get(Calendar.YEAR)
 && day.get(Calendar.DAY_OF_YEAR) == other.get(Calendar.DAY_OF_YEAR);
  }

  @NonNull
  private Calendar calendar(long utcSec)
  {
    final Calendar calendar = Calendar.getInstance(mClock.getTimeZone());
    calendar.setTimeInMillis(TimeUnit.SECONDS.toMillis(utcSec));
    return calendar;
  }

  @NonNull
  private String clock(long utcSec)
  {
    return mClock.format(new Date(TimeUnit.SECONDS.toMillis(utcSec)));
  }

  @NonNull
  private String departure(@NonNull JourneysView.Ride ride)
  {
    final String time = clock(ride.departureUtc());
    if (ride.realtime())
      return time + DepartureTimesFormatter.deviation(ride.departureUtc() - ride.scheduledDepartureUtc());
    return ride.approximateDeparture() ? "~" + time : time;
  }

  @NonNull
  private String duration(long minutes)
  {
    final long hours = TimeUnit.MINUTES.toHours(minutes);
    if (hours == 0)
      return minutes + " " + mTexts.minute();
    return hours + " " + mTexts.hour() + " " + String.format(Locale.ROOT, "%02d", minutes % 60) + " " + mTexts.minute();
  }
}

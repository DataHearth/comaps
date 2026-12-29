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
import java.util.function.BiFunction;
import java.util.function.IntFunction;

/// Texts of the journeys: "14:07 → 14:41", "34 min", "walk 4 · [B] 14:12 ● · [41] ~14:27". Days are those of the time
/// zone of the clock.
final class JourneyFormatter
{
  private static final long NONE_BEFORE_SEC = TimeUnit.HOURS.toSeconds(2);

  /// Formats where the text goes on: walk with a number of minutes, noneBefore with a time, spoken with the departure,
  /// the arrival and the duration, stepWalk with a duration and a distance, stepDirection with a stop and the end of
  /// the line, stepAlight with a stop, stepAlightUnnamed without. stops takes their number, distance takes meters.
  record Texts(@NonNull String minute, @NonNull String hour, @NonNull String tomorrow, @NonNull String walk,
               @NonNull String noneBefore, @NonNull String realtime, @NonNull String spoken, @NonNull String stepWalk,
               @NonNull String stepDirection, @NonNull String stepAlight, @NonNull String stepAlightUnnamed,
               @NonNull String stepArrival, @NonNull String missedConnection, @NonNull String cancelled,
               @NonNull IntFunction<String> stops, @NonNull IntFunction<String> distance)
  {}

  sealed interface Piece permits WalkPiece, RidePiece {}

  record WalkPiece(@NonNull String text) implements Piece {}

  record RidePiece(@NonNull String line, int color, int textColor, @NonNull String time, boolean realtime,
                   boolean broken) implements Piece
  {}

  /// A line of the detail: "14:12 [B] Jean Jaurès → towards Ramonville", and the note under it, "5 stops, 9 min". Only
  /// a ride has a line and its colors. broken says why it cannot be taken any more, and is empty for the others.
  record StepRow(@NonNull String time, boolean realtime, @NonNull String line, int color, int textColor,
                 @NonNull String broken, @NonNull String text, @NonNull String note, @NonNull String spoken)
  {}

  /// broken says why the journey cannot be made any more, and is empty for the others.
  record Row(@NonNull String broken, @NonNull String ends, @NonNull String duration, @NonNull List<Piece> pieces,
             @NonNull String spoken)
  {}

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
    final String arrival =
        withDay(clock(journey.arrivalUtc()), journey.arrivalUtc(), journey, nowUtcSec, tomorrowInASentence());
    final String duration = duration(minutesBetween(journey.departureUtc(), journey.arrivalUtc()));

    final String broken = broken(journey.breakKind());
    final List<Piece> pieces = new ArrayList<>();
    final StringBuilder spoken = new StringBuilder();
    if (!broken.isEmpty())
      spoken.append(broken).append(", ");
    spoken.append(String.format(Locale.ROOT, mTexts.spoken(),
                                time(journey.departureUtc(), nowUtcSec, tomorrowInASentence()), arrival, duration));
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
        final String line = line(ride);
        final String time = departure(ride);
        pieces.add(new RidePiece(line, ride.color(), ride.textColor(), time, ride.realtimeDeparture(),
                                 ride.breakKind() != JourneysView.BREAK_NONE));
        spoken.append(", ").append(line).append(' ').append(
            withDay(time, ride.departureUtc(), journey, nowUtcSec, tomorrowInASentence()));
        if (ride.realtimeDeparture())
          spoken.append(' ').append(mTexts.realtime());
        if (ride.breakKind() != JourneysView.BREAK_NONE)
          spoken.append(' ').append(broken(ride.breakKind()));
      }
    }
    return new Row(broken, departure + mArrow + arrival, duration, pieces, spoken.toString());
  }

  @NonNull
  List<StepRow> steps(@NonNull JourneysView.Journey journey, long nowUtcSec)
  {
    final BiFunction<String, Long, String> withDay =
        (time, utcSec) -> withDay(time, utcSec, journey, nowUtcSec, mTexts.tomorrow());
    final List<StepRow> rows = new ArrayList<>();
    final JourneysView.Step[] steps = journey.steps();
    if (steps.length > 0)
    {
      final String walk = walkText(steps[0]);
      if (!walk.isEmpty())
        rows.add(stepRow(clock(journey.departureUtc()), false, walk, ""));
    }
    for (int i = 0; i < steps.length; ++i)
    {
      if (!(steps[i] instanceof JourneysView.Ride ride))
        continue;
      final String direction =
          ride.headsign().isEmpty()
              ? ride.from()
              : String.format(Locale.ROOT, mTexts.stepDirection(), ride.from(), ride.headsign()).trim();
      final String length =
          mTexts.stops().apply(ride.stops()) + ", " + duration(minutesBetween(ride.departureUtc(), ride.arrivalUtc()));
      rows.add(stepRow(withDay.apply(departure(ride), ride.departureUtc()), ride.realtimeDeparture(), line(ride),
                       ride.color(), ride.textColor(), broken(ride.breakKind()), direction, length));
      final String alight = ride.to().trim().isEmpty() ? mTexts.stepAlightUnnamed()
                                                       : String.format(Locale.ROOT, mTexts.stepAlight(), ride.to());
      rows.add(stepRow(withDay.apply(arrival(ride), ride.arrivalUtc()), ride.realtimeArrival(), alight,
                       i + 1 < steps.length ? walkText(steps[i + 1]) : ""));
    }
    rows.add(
        stepRow(withDay.apply(clock(journey.arrivalUtc()), journey.arrivalUtc()), false, mTexts.stepArrival(), ""));
    return rows;
  }

  @NonNull
  private String broken(int breakKind)
  {
    return switch (breakKind)
    {
      case JourneysView.BREAK_MISSED_CONNECTION -> mTexts.missedConnection();
      case JourneysView.BREAK_CANCELLED -> mTexts.cancelled();
      default -> "";
    };
  }

  /// Empty for a ride, and for a walk of less than a minute.
  @NonNull
  private String walkText(@NonNull JourneysView.Step step)
  {
    if (!(step instanceof JourneysView.Walk walk) || walk.minutes() == 0)
      return "";
    return String.format(Locale.ROOT, mTexts.stepWalk(), (walk.estimated() ? "~" : "") + duration(walk),
                         mTexts.distance().apply(walk.meters()));
  }

  @NonNull
  private StepRow stepRow(@NonNull String time, boolean realtime, @NonNull String text, @NonNull String note)
  {
    return stepRow(time, realtime, "", 0, 0, "", text, note);
  }

  @NonNull
  private StepRow stepRow(@NonNull String time, boolean realtime, @NonNull String line, int color, int textColor,
                          @NonNull String broken, @NonNull String text, @NonNull String note)
  {
    final StringBuilder spoken = new StringBuilder(realtime ? time + " " + mTexts.realtime() : time);
    for (String part : List.of(line, broken, withoutArrow(text), note))
      if (!part.isEmpty())
        spoken.append(", ").append(part);
    return new StepRow(time, realtime, line, color, textColor, broken, text, note, spoken.toString());
  }

  // Speech engines skip the arrow of "Jean Jaurès → towards Ramonville", or say its name.
  @NonNull
  private static String withoutArrow(@NonNull String text)
  {
    return text.replaceAll("\\s*[\u2190\u2192]\\s*", ", ").replaceFirst("^, ", "");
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
    if (view.timeKind == TransitJourneys.KIND_ARRIVE)
      return null;
    // The journey that the user selected stays in the list even when it leaves before the time asked, or is broken.
    int i = 0;
    while (i < view.journeys.length && (view.journeys[i].broken() || view.journeys[i].departureUtc() < view.timeUtc))
      ++i;
    if (i == view.journeys.length)
      return null;
    final long firstUtc = view.journeys[i].departureUtc();
    if (firstUtc - view.timeUtc <= NONE_BEFORE_SEC)
      return null;
    return String.format(Locale.ROOT, mTexts.noneBefore(), time(firstUtc, nowUtcSec, tomorrowInASentence()));
  }

  /// "16:40", "Tomorrow 06:12", "Wed 30 Dec 06:12".
  @NonNull
  String time(long utcSec, long nowUtcSec)
  {
    return time(utcSec, nowUtcSec, mTexts.tomorrow());
  }

  @NonNull
  private String time(long utcSec, long nowUtcSec, @NonNull String tomorrow)
  {
    final String clock = clock(utcSec);
    return isSameDay(calendar(nowUtcSec), utcSec) ? clock : dayName(utcSec, nowUtcSec, tomorrow) + " " + clock;
  }

  /// A time of a journey: without a day, it is of the day of the departure.
  @NonNull
  private String withDay(@NonNull String time, long utcSec, @NonNull JourneysView.Journey journey, long nowUtcSec,
                         @NonNull String tomorrow)
  {
    return isSameDay(calendar(journey.departureUtc()), utcSec) ? time
                                                               : dayName(utcSec, nowUtcSec, tomorrow) + " " + time;
  }

  @NonNull
  private String dayName(long utcSec, long nowUtcSec, @NonNull String tomorrow)
  {
    final Calendar day = calendar(nowUtcSec);
    day.add(Calendar.DAY_OF_MONTH, 1);
    return isSameDay(day, utcSec) ? tomorrow : mDay.format(new Date(TimeUnit.SECONDS.toMillis(utcSec)));
  }

  @NonNull
  private String tomorrowInASentence()
  {
    return mTexts.tomorrow().toLowerCase(Locale.getDefault());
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
  private static String line(@NonNull JourneysView.Ride ride)
  {
    return ride.shortName().isEmpty() ? ride.longName() : ride.shortName();
  }

  @NonNull
  private String departure(@NonNull JourneysView.Ride ride)
  {
    return passage(ride.departureUtc(), ride.scheduledDepartureUtc(), ride.realtimeDeparture(),
                   ride.approximateDeparture());
  }

  @NonNull
  private String arrival(@NonNull JourneysView.Ride ride)
  {
    return passage(ride.arrivalUtc(), ride.scheduledArrivalUtc(), ride.realtimeArrival(), ride.approximateArrival());
  }

  @NonNull
  private String passage(long utcSec, long scheduledUtcSec, boolean realtime, boolean approximate)
  {
    final String time = clock(utcSec);
    if (realtime)
      return time + DepartureTimesFormatter.deviation(utcSec - scheduledUtcSec);
    return approximate ? "~" + time : time;
  }

  /// Between the times as they are shown, without their seconds.
  private static long minutesBetween(long fromUtcSec, long toUtcSec)
  {
    return TimeUnit.SECONDS.toMinutes(toUtcSec) - TimeUnit.SECONDS.toMinutes(fromUtcSec);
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

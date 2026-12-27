package app.organicmaps.sdk.transit;

import androidx.annotation.Keep;
import androidx.annotation.NonNull;
import androidx.annotation.Nullable;

// Created by native code.
public final class JourneysView
{
  public static final int STATUS_IDLE = 0, STATUS_SEARCHING = 1, STATUS_READY = 2, STATUS_NO_TIMETABLE = 3,
                          STATUS_NO_JOURNEY = 4, STATUS_MISSING_MAPS = 5;

  @Keep
  public interface Step {}

  /// minutes is rounded up, but 0 for less than one.
  @Keep
  public record Walk(int minutes, int meters, boolean estimated) implements Step
  {}

  /// departureUtc is the estimate when realtime, else scheduledDepartureUtc.
  @Keep
  public record Ride(@NonNull String networkId, @NonNull String shortName, @NonNull String longName, int color,
                     int textColor, @NonNull String headsign, @NonNull String from, @NonNull String to, int stops,
                     long departureUtc, long scheduledDepartureUtc, long arrivalUtc, boolean realtime,
                     boolean approximateDeparture, boolean approximateArrival) implements Step
  {}

  @Keep
  public record Journey(long departureUtc, long arrivalUtc, @NonNull Step[] steps)
  {}

  /// Ready while there is a journey that the user selected, whatever the last search found.
  public final int status;
  /// What the last search found; idle until there is an answer.
  public final int found;
  /// One of TransitJourneys.KIND_*.
  public final int timeKind;
  public final long timeUtc;
  /// Sorted by departure.
  @NonNull
  public final Journey[] journeys;
  public final int selected;
  @Nullable
  public final Walk walkOnly;
  /// Whether nativeShowNext() has something to start from. The journey that the user selected is not enough.
  public final boolean hasNext;

  @Keep
  public JourneysView(int status, int found, int timeKind, long timeUtc, @NonNull Journey[] journeys, int selected,
                      @Nullable Walk walkOnly, boolean hasNext)
  {
    this.status = status;
    this.found = found;
    this.timeKind = timeKind;
    this.timeUtc = timeUtc;
    this.journeys = journeys;
    this.selected = selected;
    this.walkOnly = walkOnly;
    this.hasNext = hasNext;
  }
}

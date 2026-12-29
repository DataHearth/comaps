package app.organicmaps.sdk.transit;

import androidx.annotation.Keep;
import androidx.annotation.NonNull;
import androidx.annotation.Nullable;

// Created by native code.
public final class JourneysView
{
  public static final int STATUS_IDLE = 0, STATUS_SEARCHING = 1, STATUS_READY = 2, STATUS_NO_TIMETABLE = 3,
                          STATUS_NO_JOURNEY = 4, STATUS_MISSING_MAPS = 5;
  public static final int BREAK_NONE = 0, BREAK_MISSED_CONNECTION = 1, BREAK_CANCELLED = 2;

  @Keep
  public interface Step {}

  /// minutes is rounded up, but 0 for less than one.
  @Keep
  public record Walk(int minutes, int meters, boolean estimated) implements Step
  {}

  /// departureUtc is the estimate when realtimeDeparture, else scheduledDepartureUtc; the same for the arrival.
  /// breakKind is one of BREAK_*: BREAK_MISSED_CONNECTION when the ride before arrives too late for this one.
  @Keep
  public record Ride(@NonNull String networkId, @NonNull String shortName, @NonNull String longName, int color,
                     int textColor, @NonNull String headsign, @NonNull String from, @NonNull String to, int stops,
                     long departureUtc, long scheduledDepartureUtc, long arrivalUtc, long scheduledArrivalUtc,
                     boolean realtimeDeparture, boolean realtimeArrival, boolean approximateDeparture,
                     boolean approximateArrival, int breakKind) implements Step
  {}

  /// breakKind is one of BREAK_*. Only the journey that the user selected stays when it breaks.
  @Keep
  public record Journey(long departureUtc, long arrivalUtc, int breakKind, @NonNull Step[] steps,
                        @NonNull StopBoard.Alert[] alerts)
  {
    public boolean broken()
    {
      return breakKind != BREAK_NONE;
    }
  }

  /// Ready while there is a journey that the user selected, whatever the last search found.
  public final int status;
  /// What the last search found; idle until there is an answer. Without timetables, what became of the route without
  /// them when nobody was told that there is none.
  public final int found;
  /// False when the last search found no timetable near one of the ends, whatever found says of the other route.
  public final boolean hasTimetables;
  /// One of TransitJourneys.KIND_*.
  public final int timeKind;
  public final long timeUtc;
  /// Sorted by departure.
  @NonNull
  public final Journey[] journeys;
  public final int selected;
  /// Else the first journey is, for want of a choice.
  public final boolean selectedByUser;
  @Nullable
  public final Walk walkOnly;
  /// Whether nativeShowNext() has something to start from. The journey that the user selected is not enough.
  public final boolean hasNext;
  /// When the last timetable ends, in days since 1970-01-01. 0 without any.
  public final int lastDay;
  /// Networks near the points that the search left out.
  @NonNull
  public final StopBoard.Expired[] expired;
  /// Of the start and of the end, in this order: those with networks that are not installed.
  @NonNull
  public final String[] mapsWithSuggestions;
  /// As in StopBoard, for the networks of the journeys.
  public final boolean manualRefresh;
  public final long realtimeAtUtc;

  @Keep
  public JourneysView(int status, int found, boolean hasTimetables, int timeKind, long timeUtc,
                      @NonNull Journey[] journeys, int selected, boolean selectedByUser, @Nullable Walk walkOnly,
                      boolean hasNext, int lastDay, @NonNull StopBoard.Expired[] expired,
                      @NonNull String[] mapsWithSuggestions, boolean manualRefresh, long realtimeAtUtc)
  {
    this.status = status;
    this.found = found;
    this.hasTimetables = hasTimetables;
    this.timeKind = timeKind;
    this.timeUtc = timeUtc;
    this.journeys = journeys;
    this.selected = selected;
    this.selectedByUser = selectedByUser;
    this.walkOnly = walkOnly;
    this.hasNext = hasNext;
    this.lastDay = lastDay;
    this.expired = expired;
    this.mapsWithSuggestions = mapsWithSuggestions;
    this.manualRefresh = manualRefresh;
    this.realtimeAtUtc = realtimeAtUtc;
  }
}

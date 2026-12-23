package app.organicmaps.sdk.transit;

import androidx.annotation.Keep;
import androidx.annotation.NonNull;

// Created by native code.
public final class StopBoard
{
  public static final int STATUS_NO_NETWORK = 0, STATUS_OK = 1, STATUS_NO_MORE_TODAY = 2, STATUS_NO_SERVICE = 3,
                          STATUS_EXPIRED = 4;

  /// timeUtc is the estimate when realtime and not cancelled, else scheduledUtc.
  @Keep
  public record Departure(long timeUtc, long scheduledUtc, boolean realtime, boolean cancelled)
  {}

  @Keep
  public record Row(@NonNull String networkId, @NonNull String shortName, @NonNull String longName, int color,
                    int textColor, @NonNull String headsign, @NonNull Departure[] departures, boolean nextDay)
  {}

  @Keep
  public record Expired(@NonNull String networkId, @NonNull String networkName, int validToDays)
  {}

  @Keep
  public record Alert(@NonNull String networkId, @NonNull String title, @NonNull String text)
  {}

  public final int status;
  @NonNull
  public final Row[] rows;
  @NonNull
  public final Expired[] expired;
  @NonNull
  public final Alert[] alerts;
  public final boolean suggestInstall;
  /// A real-time feed of the stop is only downloaded when the user asks.
  public final boolean manualRefresh;
  /// Oldest last download among those feeds; 0 before the first.
  public final long realtimeAtUtc;

  @Keep
  public StopBoard(int status, @NonNull Row[] rows, @NonNull Expired[] expired, @NonNull Alert[] alerts,
                   boolean suggestInstall, boolean manualRefresh, long realtimeAtUtc)
  {
    this.status = status;
    this.rows = rows;
    this.expired = expired;
    this.alerts = alerts;
    this.suggestInstall = suggestInstall;
    this.manualRefresh = manualRefresh;
    this.realtimeAtUtc = realtimeAtUtc;
  }
}

package app.organicmaps.sdk.transit;

import androidx.annotation.Keep;
import androidx.annotation.NonNull;

// Created by native code.
public final class StopBoard
{
  public static final int STATUS_NO_NETWORK = 0, STATUS_OK = 1, STATUS_NO_MORE_TODAY = 2, STATUS_NO_SERVICE = 3,
                          STATUS_EXPIRED = 4;

  @Keep
  public record Row(@NonNull String networkId, @NonNull String shortName, @NonNull String longName, int color,
                    int textColor, @NonNull String headsign, @NonNull long[] departuresUtcSec, boolean nextDay)
  {}

  @Keep
  public record Expired(@NonNull String networkId, @NonNull String networkName, int validToDays)
  {}

  public final int status;
  @NonNull
  public final Row[] rows;
  @NonNull
  public final Expired[] expired;
  public final boolean suggestInstall;

  @Keep
  public StopBoard(int status, @NonNull Row[] rows, @NonNull Expired[] expired, boolean suggestInstall)
  {
    this.status = status;
    this.rows = rows;
    this.expired = expired;
    this.suggestInstall = suggestInstall;
  }
}

package app.organicmaps.sdk.transit;

import androidx.annotation.Nullable;

public final class TransitDepartures
{
  private TransitDepartures() {}

  /// Null when the selected object is not a stop or a station.
  @Nullable
  public static native StopBoard nativeGetForSelection();
}

package app.organicmaps.sdk.transit;

import androidx.annotation.Nullable;

public final class TransitDepartures
{
  private TransitDepartures() {}

  /// Null when the selected object is not a stop or a station.
  @Nullable
  public static native StopBoard nativeGetForSelection();

  /// Real-time feeds are downloaded only for the stop of an open card: true while the card shows the selection.
  public static native void nativeWatchSelection(boolean open);

  /// Downloads now the feeds of the watched stop, and of the journeys of an open panel, that are not refreshed
  /// automatically.
  public static native void nativeRefreshRealtime();
}

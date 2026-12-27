package app.organicmaps.sdk.transit;

import androidx.annotation.Keep;
import androidx.annotation.NonNull;
import androidx.annotation.Nullable;

/// The journeys with timetables between the points of the route. Only for the main thread.
public final class TransitJourneys
{
  public static final int KIND_NOW = 0, KIND_DEPART = 1, KIND_ARRIVE = 2;

  public interface Listener
  {
    // Called from JNI.
    @Keep
    void onJourneysChanged();
  }

  private TransitJourneys() {}

  @NonNull
  public static native JourneysView nativeGet();

  /// The user chose this one: it stays, selected, until it arrives. An index that does not exist does nothing.
  public static native void nativeSelect(int index);

  /// Later journeys, or earlier ones with KIND_ARRIVE.
  public static native void nativeShowNext();

  /// The time is ignored with KIND_NOW.
  public static native void nativeSetTime(int kind, long utc);

  /// Searches start by themselves and real-time feeds are downloaded only while the panel is visible.
  public static native void nativeSetPanelOpen(boolean open);

  /// Moves the map so that the journey is in this part of it, in pixels, if the user asked for it and has not seen it
  /// yet. Without this call the map does not move.
  public static native void nativeFrameJourney(int left, int top, int right, int bottom);

  public static native void nativeSetListener(@Nullable Listener listener);
}

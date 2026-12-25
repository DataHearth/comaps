package app.organicmaps.routing;

import android.content.Context;
import android.location.Location;
import android.os.SystemClock;
import androidx.annotation.NonNull;
import androidx.annotation.Nullable;
import app.organicmaps.R;
import app.organicmaps.sdk.Framework;
import app.organicmaps.sdk.routing.SpeedCameraInfo;
import app.organicmaps.sdk.routing.SpeedCameraWarnings;
import app.organicmaps.sdk.sound.MediaPlayerWrapper;
import app.organicmaps.sdk.sound.TtsPlayer;
import java.util.concurrent.TimeUnit;

/// Warns about speed cameras without a route.
public class SpeedCameraWarner
{
  /// After this time without a new position, the car may already have passed the camera.
  public static final long MAX_LOCATION_AGE_MS = 3000;

  @NonNull
  private final MediaPlayerWrapper mPlayer;

  public SpeedCameraWarner(@NonNull Context context)
  {
    mPlayer = new MediaPlayerWrapper(context.getApplicationContext());
  }

  /**
   * @return the camera to show on the screen.
   */
  @Nullable
  public SpeedCameraInfo onLocation(@NonNull Location location)
  {
    // LocationHelper sends the last known location to a new listener, even if the car was there an hour ago.
    if (SystemClock.elapsedRealtimeNanos() - location.getElapsedRealtimeNanos()
        > TimeUnit.MILLISECONDS.toNanos(MAX_LOCATION_AGE_MS))
      return null;

    final SpeedCameraWarnings warnings = Framework.nativeUpdateSpeedCamerasWithoutRoute(
        location.getTime(), location.getLatitude(), location.getLongitude(),
        location.hasSpeed() ? location.getSpeed() : -1, location.hasBearing() ? location.getBearing() : -1);
    TtsPlayer.INSTANCE.playTurnNotifications(warnings.voice);
    if (warnings.beep)
      mPlayer.playbackAfterSpeech(R.raw.speed_cams_beep);
    return warnings.camera;
  }

  public void stop()
  {
    Framework.nativeStopSpeedCamerasWithoutRoute();
    release();
  }

  public void release()
  {
    mPlayer.release();
  }
}

package app.organicmaps.sdk.routing;

import androidx.annotation.Keep;
import androidx.annotation.NonNull;
import app.organicmaps.sdk.util.Distance;

// Called from JNI.
@Keep
@SuppressWarnings("unused")
public final class SpeedCameraInfo
{
  @NonNull
  public final Distance distance;
  // Speed limit of the camera in meters per second, negative if unknown.
  public final double limitMps;
  public final boolean limitExceeded;

  private SpeedCameraInfo(@NonNull Distance distance, double limitMps, boolean limitExceeded)
  {
    this.distance = distance;
    this.limitMps = limitMps;
    this.limitExceeded = limitExceeded;
  }
}

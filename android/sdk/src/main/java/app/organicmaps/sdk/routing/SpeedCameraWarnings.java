package app.organicmaps.sdk.routing;

import androidx.annotation.Keep;
import androidx.annotation.NonNull;
import androidx.annotation.Nullable;

// Called from JNI.
@Keep
@SuppressWarnings("unused")
public final class SpeedCameraWarnings
{
  @Nullable
  public final SpeedCameraInfo camera;
  @NonNull
  public final String[] voice;
  public final boolean beep;

  private SpeedCameraWarnings(@Nullable SpeedCameraInfo camera, @NonNull String[] voice, boolean beep)
  {
    this.camera = camera;
    this.voice = voice;
    this.beep = beep;
  }
}

package app.organicmaps.car;

import android.location.Location;
import android.os.Handler;
import androidx.annotation.NonNull;
import app.organicmaps.car.renderer.Renderer;
import app.organicmaps.routing.SpeedCameraWarner;
import app.organicmaps.sdk.location.LocationHelper;
import app.organicmaps.sdk.location.LocationListener;
import app.organicmaps.sdk.routing.RoutingController;
import app.organicmaps.sdk.routing.SpeedCameraInfo;

/**
 * Warns about speed cameras in the car without a route. It belongs to the session, because each map screen stops when
 * another one opens, which would announce the same camera again.
 */
final class SpeedCameraController
{
  @NonNull
  private final LocationHelper mLocationHelper;
  @NonNull
  private final Renderer mRenderer;
  @NonNull
  private final SpeedCameraWarner mWarner;
  @NonNull
  private final Handler mHandler;
  @NonNull
  private final LocationListener mLocationListener = this::onLocation;
  @NonNull
  private final Runnable mHideBanner;
  private boolean mStarted;
  private boolean mWarning;

  SpeedCameraController(@NonNull LocationHelper locationHelper, @NonNull Renderer renderer,
                        @NonNull SpeedCameraWarner warner, @NonNull Handler handler)
  {
    mLocationHelper = locationHelper;
    mRenderer = renderer;
    mWarner = warner;
    mHandler = handler;
    mHideBanner = () -> mRenderer.setSpeedCamera(null);
  }

  void start()
  {
    if (mStarted)
      return;

    mStarted = true;
    mLocationHelper.addListener(mLocationListener);
  }

  void stop()
  {
    // The core has a single state for the phone and the car: don't reset the warnings of the phone.
    if (!mStarted)
      return;

    mStarted = false;
    mWarning = false;
    mLocationHelper.removeListener(mLocationListener);
    mHandler.removeCallbacks(mHideBanner);
    mWarner.stop();
    mRenderer.setSpeedCamera(null);
  }

  private void onLocation(@NonNull Location location)
  {
    mHandler.removeCallbacks(mHideBanner);
    if (RoutingController.get().isNavigating())
    {
      if (mWarning)
        mWarner.stop();
      mWarning = false;
      // NavigationScreen already shows the cameras of the route in the banner.
      return;
    }

    mWarning = true;
    final SpeedCameraInfo camera = mWarner.onLocation(location);
    mRenderer.setSpeedCamera(camera);
    if (camera != null)
      mHandler.postDelayed(mHideBanner, SpeedCameraWarner.MAX_LOCATION_AGE_MS);
  }
}

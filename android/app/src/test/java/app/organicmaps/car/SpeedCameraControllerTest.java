package app.organicmaps.car;

import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.mockStatic;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoInteractions;
import static org.mockito.Mockito.when;

import android.location.Location;
import android.os.Handler;
import app.organicmaps.car.renderer.Renderer;
import app.organicmaps.routing.SpeedCameraWarner;
import app.organicmaps.sdk.location.LocationHelper;
import app.organicmaps.sdk.location.LocationListener;
import app.organicmaps.sdk.routing.RoutingController;
import app.organicmaps.sdk.routing.SpeedCameraInfo;
import org.junit.After;
import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Mock;
import org.mockito.MockedStatic;
import org.mockito.junit.MockitoJUnitRunner;

@RunWith(MockitoJUnitRunner.class)
public class SpeedCameraControllerTest
{
  private final Location mLocation = mock(Location.class);
  private final SpeedCameraInfo mCamera = mock(SpeedCameraInfo.class);
  @Mock
  private LocationHelper mLocationHelper;
  @Mock
  private Renderer mRenderer;
  @Mock
  private SpeedCameraWarner mWarner;
  @Mock
  private Handler mHandler;
  @Mock
  private RoutingController mRouting;
  private MockedStatic<RoutingController> mRoutingStatic;
  private SpeedCameraController mController;

  @Before
  public void setUp()
  {
    mRoutingStatic = mockStatic(RoutingController.class);
    mRoutingStatic.when(RoutingController::get).thenReturn(mRouting);
    mController = new SpeedCameraController(mLocationHelper, mRenderer, mWarner, mHandler);
  }

  @After
  public void tearDown()
  {
    mRoutingStatic.close();
  }

  private LocationListener start()
  {
    mController.start();
    final ArgumentCaptor<LocationListener> listener = ArgumentCaptor.forClass(LocationListener.class);
    verify(mLocationHelper).addListener(listener.capture());
    return listener.getValue();
  }

  private LocationListener startWithCamera()
  {
    when(mWarner.onLocation(mLocation)).thenReturn(mCamera);
    final LocationListener listener = start();
    listener.onLocationUpdated(mLocation);
    verify(mRenderer).setSpeedCamera(mCamera);
    return listener;
  }

  @Test
  public void test_passed_camera_is_hidden()
  {
    final LocationListener listener = startWithCamera();
    when(mWarner.onLocation(mLocation)).thenReturn(null);
    listener.onLocationUpdated(mLocation);
    verify(mRenderer).setSpeedCamera(null);
  }

  @Test
  public void test_camera_is_hidden_without_new_location()
  {
    startWithCamera();
    final ArgumentCaptor<Runnable> hide = ArgumentCaptor.forClass(Runnable.class);
    verify(mHandler).postDelayed(hide.capture(), eq(SpeedCameraWarner.MAX_LOCATION_AGE_MS));
    verify(mRenderer, never()).setSpeedCamera(null);
    hide.getValue().run();
    verify(mRenderer).setSpeedCamera(null);
  }

  @Test
  public void test_new_location_keeps_camera()
  {
    final LocationListener listener = startWithCamera();
    final ArgumentCaptor<Runnable> hide = ArgumentCaptor.forClass(Runnable.class);
    verify(mHandler).postDelayed(hide.capture(), eq(SpeedCameraWarner.MAX_LOCATION_AGE_MS));
    clearInvocations(mHandler);
    listener.onLocationUpdated(mLocation);
    verify(mHandler).removeCallbacks(hide.getValue());
    verify(mRenderer, never()).setSpeedCamera(null);
  }

  @Test
  public void test_second_start_does_not_announce_again()
  {
    startWithCamera();
    mController.start();
    verify(mLocationHelper, times(1)).addListener(any());
    verify(mWarner, never()).stop();
    verify(mRenderer, never()).setSpeedCamera(null);
  }

  @Test
  public void test_stop()
  {
    final LocationListener listener = startWithCamera();
    clearInvocations(mHandler);
    mController.stop();
    verify(mLocationHelper).removeListener(listener);
    verify(mHandler).removeCallbacks(any());
    verify(mWarner).stop();
    verify(mRenderer).setSpeedCamera(null);
  }

  @Test
  public void test_stop_keeps_warnings_of_phone()
  {
    mController.stop();
    verifyNoInteractions(mWarner, mRenderer);
  }

  @Test
  public void test_navigation_leaves_banner_to_its_screen()
  {
    final LocationListener listener = startWithCamera();
    clearInvocations(mWarner, mRenderer, mHandler);
    when(mRouting.isNavigating()).thenReturn(true);
    listener.onLocationUpdated(mLocation);
    listener.onLocationUpdated(mLocation);
    verify(mWarner, times(1)).stop();
    verify(mWarner, never()).onLocation(any());
    verify(mHandler, never()).postDelayed(any(), eq(SpeedCameraWarner.MAX_LOCATION_AGE_MS));
    verifyNoInteractions(mRenderer);

    when(mRouting.isNavigating()).thenReturn(false);
    listener.onLocationUpdated(mLocation);
    verify(mRenderer).setSpeedCamera(mCamera);
  }
}

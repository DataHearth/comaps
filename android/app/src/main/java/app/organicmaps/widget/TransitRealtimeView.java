package app.organicmaps.widget;

import android.animation.ObjectAnimator;
import android.animation.ValueAnimator;
import android.content.Context;
import android.graphics.drawable.Drawable;
import android.os.SystemClock;
import android.text.format.DateFormat;
import android.util.AttributeSet;
import android.view.LayoutInflater;
import android.view.View;
import android.view.animation.LinearInterpolator;
import android.widget.LinearLayout;
import androidx.annotation.NonNull;
import androidx.annotation.Nullable;
import app.organicmaps.R;
import app.organicmaps.sdk.transit.TransitDepartures;
import app.organicmaps.util.UiUtils;
import com.google.android.material.button.MaterialButton;
import com.google.android.material.textview.MaterialTextView;
import java.util.concurrent.TimeUnit;

/// The age of the real-time estimates that are only downloaded on request, and the button that asks for new ones.
public final class TransitRealtimeView extends LinearLayout
{
  private static final long TIMEOUT_MS = TimeUnit.SECONDS.toMillis(15);
  private static final long SPIN_DURATION_MS = 900;
  private static final int SPIN_LEVELS = 10000;

  private final MaterialTextView mText;
  private final MaterialButton mButton;
  private final Runnable mTimeoutTask = this::updateSpin;
  @Nullable
  private Runnable mOnRequest;
  private long mAtUtc;
  // A refresh the user asked for runs until the estimates are newer than these, or the timeout.
  private long mRequestedMs;
  private long mRequestedFromUtc;
  @Nullable
  private ObjectAnimator mSpin;

  public TransitRealtimeView(@NonNull Context context, @Nullable AttributeSet attrs)
  {
    super(context, attrs);
    setOrientation(VERTICAL);
    LayoutInflater.from(context).inflate(R.layout.item_transit_realtime, this);
    mText = findViewById(R.id.transit_realtime_text);
    TransitAccessibility.showAlone(mText);
    mButton = findViewById(R.id.transit_realtime_refresh);
    mButton.setOnClickListener(v -> request());
    UiUtils.hide(this);
  }

  /// Runs once the user has asked for a refresh.
  public void setOnRequest(@NonNull Runnable onRequest)
  {
    mOnRequest = onRequest;
  }

  /// Both as in StopBoard.
  public void show(boolean manualRefresh, long realtimeAtUtc)
  {
    mAtUtc = realtimeAtUtc;
    UiUtils.showIf(manualRefresh, this);
    if (manualRefresh)
    {
      final long atMs = TimeUnit.SECONDS.toMillis(realtimeAtUtc);
      mText.setText(realtimeAtUtc == 0 ? getContext().getString(R.string.transit_realtime_never)
                                       : getContext().getString(R.string.transit_realtime_at,
                                                                DateFormat.getTimeFormat(getContext()).format(atMs)));
    }
    updateSpin();
  }

  /// Forgets the request in progress: the next estimates are of something else.
  public void reset()
  {
    mRequestedMs = 0;
    updateSpin();
  }

  public boolean isRefreshing()
  {
    if (mRequestedMs != 0 && (mAtUtc > mRequestedFromUtc || SystemClock.elapsedRealtime() - mRequestedMs >= TIMEOUT_MS))
      mRequestedMs = 0;
    return mRequestedMs != 0;
  }

  @Override
  protected void onWindowVisibilityChanged(int visibility)
  {
    super.onWindowVisibilityChanged(visibility);
    if (visibility == View.VISIBLE)
      updateSpin();
    else
      stopSpin();
  }

  private void request()
  {
    if (isRefreshing())
      return;
    mRequestedMs = SystemClock.elapsedRealtime();
    mRequestedFromUtc = mAtUtc;
    TransitDepartures.nativeRefreshRealtime();
    removeCallbacks(mTimeoutTask);
    postDelayed(mTimeoutTask, TIMEOUT_MS);
    updateSpin();
    if (mOnRequest != null)
      mOnRequest.run();
  }

  private void updateSpin()
  {
    if (!isRefreshing())
      stopSpin();
    else if (mSpin == null)
      startSpin();
  }

  private void startSpin()
  {
    final Drawable icon = mButton.getIcon();
    if (icon == null)
      return;
    mSpin = ObjectAnimator.ofInt(icon, "level", 0, SPIN_LEVELS);
    mSpin.setDuration(SPIN_DURATION_MS);
    mSpin.setRepeatCount(ValueAnimator.INFINITE);
    mSpin.setInterpolator(new LinearInterpolator());
    mSpin.start();
  }

  private void stopSpin()
  {
    if (mSpin == null)
      return;
    mSpin.cancel();
    mSpin = null;
    mButton.getIcon().setLevel(0);
  }
}

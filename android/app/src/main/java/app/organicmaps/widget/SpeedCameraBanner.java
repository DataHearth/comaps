package app.organicmaps.widget;

import android.content.Context;
import android.content.res.ColorStateList;
import android.util.AttributeSet;
import android.util.Pair;
import android.widget.LinearLayout;
import android.widget.TextView;
import androidx.annotation.NonNull;
import androidx.annotation.Nullable;
import androidx.core.content.ContextCompat;
import app.organicmaps.R;
import app.organicmaps.sdk.routing.SpeedCameraInfo;
import app.organicmaps.sdk.util.StringUtils;
import app.organicmaps.util.UiUtils;
import app.organicmaps.util.Utils;

public class SpeedCameraBanner extends LinearLayout
{
  @NonNull
  @SuppressWarnings("NotNullFieldNotInitialized")
  private TextView mDistance;
  @NonNull
  @SuppressWarnings("NotNullFieldNotInitialized")
  private SpeedLimitView mLimit;

  public SpeedCameraBanner(@NonNull Context context, @Nullable AttributeSet attrs)
  {
    super(context, attrs);
  }

  @Override
  protected void onFinishInflate()
  {
    super.onFinishInflate();
    mDistance = findViewById(R.id.camera_distance);
    mLimit = findViewById(R.id.camera_limit);
  }

  public void update(@Nullable SpeedCameraInfo info)
  {
    UiUtils.showIf(info != null, this);
    if (info == null)
      return;

    final Context context = getContext();
    mDistance.setText(Utils.formatDistance(context, info.distance));
    String description = context.getString(app.organicmaps.sdk.R.string.type_highway_speed_camera) + ", "
                       + info.distance.toString(context);

    final boolean hasLimit = info.limitMps >= 0;
    UiUtils.showIf(hasLimit, mLimit);
    if (hasLimit)
    {
      mLimit.setSpeedLimit(StringUtils.nativeFormatSpeed(info.limitMps), false);
      final Pair<String, String> limit = StringUtils.nativeFormatSpeedAndUnits(info.limitMps);
      description += ", " + limit.first + " " + limit.second;
    }

    setBackgroundTintList(info.limitExceeded ? ColorStateList.valueOf(ContextCompat.getColor(context, R.color.dark_red))
                                             : null);
    setContentDescription(description);
  }
}

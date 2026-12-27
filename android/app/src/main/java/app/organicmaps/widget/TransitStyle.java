package app.organicmaps.widget;

import android.content.Context;
import android.content.res.Resources;
import android.graphics.Color;
import android.graphics.drawable.GradientDrawable;
import androidx.annotation.ColorInt;
import androidx.annotation.NonNull;
import androidx.core.graphics.ColorUtils;
import app.organicmaps.util.ThemeUtils;
import com.google.android.material.textview.MaterialTextView;

/// What lines and real-time estimates look like, on a stop as in a journey.
public final class TransitStyle
{
  public static final String REALTIME_MARK = "\u25CF";
  private static final float ROUTE_CORNER_RADIUS_DP = 4;
  private static final float ROUTE_MAX_WIDTH_DP = 96;

  private TransitStyle() {}

  @ColorInt
  public static int realtimeColor(@NonNull Context context)
  {
    // colorPrimary is too dark for a text of the dark theme.
    return ThemeUtils.getColor(context, com.google.android.material.R.attr.colorSecondary);
  }

  /// The view is that of R.layout.transit_route.
  public static void showRoute(@NonNull MaterialTextView view, @NonNull String name, @ColorInt int color,
                               @ColorInt int textColor)
  {
    view.setText(name);
    view.setTextColor(routeTextColor(color, textColor));
    final GradientDrawable background = new GradientDrawable();
    background.setColor(color);
    background.setCornerRadius(ROUTE_CORNER_RADIUS_DP * view.getResources().getDisplayMetrics().density);
    view.setBackground(background);
  }

  /// A longer name is cut.
  public static int maxRouteWidth(@NonNull Resources resources)
  {
    return Math.round(ROUTE_MAX_WIDTH_DP * resources.getDisplayMetrics().density);
  }

  @ColorInt
  private static int routeTextColor(@ColorInt int color, @ColorInt int textColor)
  {
    if (color != textColor)
      return textColor;
    return ColorUtils.calculateContrast(Color.WHITE, color) >= ColorUtils.calculateContrast(Color.BLACK, color)
      ? Color.WHITE
      : Color.BLACK;
  }
}

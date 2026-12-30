package app.organicmaps.widget;

import android.view.View;
import androidx.annotation.NonNull;
import androidx.core.view.ViewCompat;
import androidx.core.view.accessibility.AccessibilityNodeInfoCompat.AccessibilityActionCompat;

/// What screen readers need of the views of stops and journeys.
public final class TransitAccessibility
{
  private TransitAccessibility() {}

  /// The view is read alone, and not with all that is around it when that takes a tap, as the place page does.
  public static void showAlone(@NonNull View view)
  {
    ViewCompat.setScreenReaderFocusable(view, true);
  }

  /// The view has a detail, open or not, that a tap opens and closes.
  public static void showExpandable(@NonNull View view, boolean isOpen)
  {
    clearExpandable(view);
    ViewCompat.replaceAccessibilityAction(
        view, isOpen ? AccessibilityActionCompat.ACTION_COLLAPSE : AccessibilityActionCompat.ACTION_EXPAND, null,
        (v, args) -> v.performClick());
  }

  public static void clearExpandable(@NonNull View view)
  {
    ViewCompat.removeAccessibilityAction(view, AccessibilityActionCompat.ACTION_EXPAND.getId());
    ViewCompat.removeAccessibilityAction(view, AccessibilityActionCompat.ACTION_COLLAPSE.getId());
  }
}

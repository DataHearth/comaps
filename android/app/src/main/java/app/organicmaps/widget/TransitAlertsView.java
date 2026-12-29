package app.organicmaps.widget;

import android.content.Context;
import android.util.AttributeSet;
import android.view.LayoutInflater;
import android.view.View;
import android.widget.LinearLayout;
import androidx.annotation.NonNull;
import androidx.annotation.Nullable;
import app.organicmaps.R;
import app.organicmaps.sdk.transit.StopBoard;
import app.organicmaps.util.UiUtils;
import com.google.android.material.button.MaterialButton;
import com.google.android.material.textview.MaterialTextView;
import java.util.HashSet;
import java.util.List;
import java.util.Set;

/// The disruptions of a stop or of a journey: the first ones until the user asks for all of them, each with its text
/// once it is tapped.
public final class TransitAlertsView extends LinearLayout
{
  private static final int FOLDED = 3;

  @NonNull
  private List<StopBoard.Alert> mAlerts = List.of();
  @NonNull
  private final Set<StopBoard.Alert> mOpen = new HashSet<>();
  private boolean mAllShown;

  public TransitAlertsView(@NonNull Context context, @Nullable AttributeSet attrs)
  {
    super(context, attrs);
    setOrientation(VERTICAL);
  }

  public void show(@NonNull List<StopBoard.Alert> alerts)
  {
    if (alerts.equals(mAlerts))
      return;
    mAlerts = alerts;
    rebuild();
  }

  /// Folds and closes them for the next ones.
  public void reset()
  {
    mOpen.clear();
    mAllShown = false;
    show(List.of());
  }

  static int shownCount(int total, boolean allShown)
  {
    return allShown ? total : Math.min(total, FOLDED);
  }

  private void rebuild()
  {
    removeAllViews();
    final LayoutInflater inflater = LayoutInflater.from(getContext());
    final int shown = shownCount(mAlerts.size(), mAllShown);
    for (StopBoard.Alert alert : mAlerts.subList(0, shown))
    {
      final View item = inflater.inflate(R.layout.item_transit_alert, this, false);
      final MaterialTextView title = item.findViewById(R.id.transit_alert_title);
      final MaterialTextView text = item.findViewById(R.id.transit_alert_text);
      title.setText(alert.title());
      text.setText(alert.text());
      showOpen(item, title, text, mOpen.contains(alert));
      item.setOnClickListener(v -> {
        final boolean open = !mOpen.remove(alert);
        if (open)
          mOpen.add(alert);
        showOpen(item, title, text, open);
      });
      addView(item);
    }
    final int hidden = mAlerts.size() - shown;
    if (hidden == 0)
      return;
    final MaterialButton more = (MaterialButton) inflater.inflate(R.layout.item_transit_alerts_more, this, false);
    more.setText(getResources().getQuantityString(R.plurals.transit_alerts_more, hidden, hidden));
    more.setOnClickListener(v -> {
      mAllShown = true;
      rebuild();
    });
    addView(more);
  }

  private static void showOpen(@NonNull View item, @NonNull MaterialTextView title, @NonNull MaterialTextView text,
                               boolean open)
  {
    if (text.length() > 0)
      TransitAccessibility.showExpandable(item, open);
    title.setMaxLines(open ? Integer.MAX_VALUE : 1);
    UiUtils.showIf(open && text.length() > 0, text);
  }
}

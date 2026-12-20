package app.organicmaps.downloader;

import android.app.Activity;
import android.content.Intent;
import android.text.TextUtils;
import android.view.View;
import androidx.annotation.NonNull;
import app.organicmaps.R;
import app.organicmaps.sdk.downloader.CountryItem;
import app.organicmaps.sdk.downloader.MapManager;
import app.organicmaps.sdk.transit.TransitNetworks;
import app.organicmaps.settings.SettingsActivity;
import com.google.android.material.snackbar.Snackbar;
import java.util.HashSet;
import java.util.List;
import java.util.Set;

/// Tells the user, once a map has finished downloading, that transit timetables exist for it.
final class TransitSuggestion
{
  // Shared by every screen that watches downloads: a map queued on one screen may finish on another.
  private static final Set<String> sPending = new HashSet<>();

  private TransitSuggestion() {}

  static void onStatusChanged(@NonNull Activity activity, @NonNull View anchor,
                              @NonNull List<MapManager.StorageCallbackData> data)
  {
    for (MapManager.StorageCallbackData item : data)
    {
      if (!item.isLeafNode)
        continue;
      if (item.newStatus == CountryItem.STATUS_ENQUEUED || item.newStatus == CountryItem.STATUS_PROGRESS)
        sPending.add(item.countryId);
      else if (item.newStatus == CountryItem.STATUS_DONE && sPending.remove(item.countryId)
               && TransitNetworks.nativeHasSuggestionsFor(item.countryId))
        show(activity, anchor, item.countryId);
    }
  }

  static void showRemovedWithMaps(@NonNull View anchor)
  {
    final String[] names = TransitNetworks.nativeTakeRemovedWithMaps();
    if (names.length == 0)
      return;
    final String message =
        anchor.getResources().getString(R.string.transit_networks_removed_with_map, TextUtils.join(", ", names));
    Snackbar.make(anchor, message, Snackbar.LENGTH_LONG).show();
  }

  private static void show(@NonNull Activity activity, @NonNull View anchor, @NonNull String countryId)
  {
    // A download ends while the user looks elsewhere: the message waits for them instead of timing out.
    final Snackbar snackbar = Snackbar.make(anchor, R.string.transit_networks_available, Snackbar.LENGTH_INDEFINITE);
    snackbar.setAction(R.string.transit_networks_view, v -> {
      final Intent intent = new Intent(activity, SettingsActivity.class);
      intent.putExtra(SettingsActivity.EXTRA_OPEN_TRANSIT_NETWORKS, true);
      intent.putExtra(SettingsActivity.EXTRA_TRANSIT_MAP, countryId);
      activity.startActivity(intent);
    });
    // Swiping it away only works inside a CoordinatorLayout, which the downloads screen is not.
    snackbar.getView().setOnClickListener(v -> snackbar.dismiss());
    snackbar.show();
  }
}

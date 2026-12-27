package app.organicmaps.routing;

import android.content.SharedPreferences;
import androidx.annotation.NonNull;
import androidx.annotation.Nullable;
import app.organicmaps.sdk.transit.JourneysView;

/// For which map of a route to say that there are timetables to install. The user may have closed it, map by map.
final class JourneySuggestions
{
  private static final String CLOSED = "transit_suggestion_closed:";

  @NonNull
  private final SharedPreferences mPrefs;

  JourneySuggestions(@NonNull SharedPreferences prefs)
  {
    mPrefs = prefs;
  }

  /// A country id, null when there is nothing to say.
  @Nullable
  String mapToSuggest(@NonNull JourneysView view)
  {
    final boolean canClose = canClose(view);
    for (String map : view.mapsWithSuggestions)
      if (!canClose || !mPrefs.getBoolean(CLOSED + map, false))
        return map;
    return null;
  }

  /// Without timetables, installing some is the only way to have journeys: the user must not lose it, even when they
  /// closed it for this map next to the journeys of another route.
  static boolean canClose(@NonNull JourneysView view)
  {
    return view.hasTimetables || view.journeys.length > 0;
  }

  void close(@NonNull String map)
  {
    mPrefs.edit().putBoolean(CLOSED + map, true).apply();
  }
}

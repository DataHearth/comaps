package app.organicmaps.routing;

import android.content.SharedPreferences;
import androidx.annotation.NonNull;
import androidx.annotation.Nullable;
import app.organicmaps.sdk.transit.JourneysView;
import app.organicmaps.sdk.transit.StopBoard;

/// What to say under the journeys of the networks that they do not take. The user may have closed the suggestion of the
/// timetables to install, map by map.
final class JourneySuggestions
{
  sealed interface Notice permits Expired, Suggestion {}

  record Expired(@NonNull StopBoard.Expired network) implements Notice {}

  /// map is a country id.
  record Suggestion(@NonNull String map, boolean canClose) implements Notice {}

  private static final String CLOSED = "transit_suggestion_closed:";
  private static final int NAME_MAX_CHARS = 40;

  @NonNull
  private final SharedPreferences mPrefs;

  JourneySuggestions(@NonNull SharedPreferences prefs)
  {
    mPrefs = prefs;
  }

  /// One at a time, for want of room: journeys may be missing because of an expired network, the other networks are
  /// only an offer. Null when there is nothing to say.
  @Nullable
  Notice notice(@NonNull JourneysView view)
  {
    if (view.expired.length > 0)
      return new Expired(withShortName(view.expired[0]));
    // The maps are known before the timetables near the ends are.
    final String map = view.found == JourneysView.STATUS_IDLE ? null : mapToSuggest(view);
    return map == null ? null : new Suggestion(map, canClose(view));
  }

  // The name comes from the feed or from the user: the date and the error of the update, which follow it, must stay in
  // sight.
  @NonNull
  private static StopBoard.Expired withShortName(@NonNull StopBoard.Expired network)
  {
    String name = network.networkName().replaceAll("[\\p{Z}\\p{Cc}]+", " ").trim();
    if (name.codePointCount(0, name.length()) > NAME_MAX_CHARS)
      name = name.substring(0, name.offsetByCodePoints(0, NAME_MAX_CHARS - 1)).trim() + "…";
    return new StopBoard.Expired(network.networkId(), name, network.validToDays());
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

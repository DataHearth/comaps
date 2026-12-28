package app.organicmaps.routing;

import androidx.annotation.NonNull;
import app.organicmaps.sdk.transit.JourneysView;
import java.util.HashSet;
import java.util.Set;

/// The networks that the journeys take.
final class JourneyNetworks
{
  @NonNull
  private Set<String> mIds = Set.of();

  /// True when the journeys take others than the last ones did. Between two questions there may be no journey: nothing
  /// is known then.
  boolean update(@NonNull JourneysView view)
  {
    final Set<String> ids = new HashSet<>();
    for (JourneysView.Journey journey : view.journeys)
      for (JourneysView.Step step : journey.steps())
        if (step instanceof JourneysView.Ride ride)
          ids.add(ride.networkId());
    if (ids.isEmpty() || ids.equals(mIds))
      return false;
    mIds = ids;
    return true;
  }
}

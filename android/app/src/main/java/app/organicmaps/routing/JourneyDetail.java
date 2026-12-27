package app.organicmaps.routing;

import androidx.annotation.NonNull;
import androidx.annotation.Nullable;
import app.organicmaps.sdk.transit.JourneysView;

/// Which journey of the list shows its steps: none, or the one that the user selected.
final class JourneyDetail
{
  @Nullable
  private String mOpenKey;

  /// What a journey keeps when it is only refreshed: its rides, without their delays.
  @NonNull
  static String keyOf(@NonNull JourneysView.Journey journey)
  {
    final StringBuilder key = new StringBuilder();
    for (JourneysView.Step step : journey.steps())
      if (step instanceof JourneysView.Ride ride)
        key.append(String.join("\n", ride.networkId(), ride.shortName(), ride.longName(), ride.from(), ride.to(),
                               String.valueOf(ride.stops()), String.valueOf(ride.scheduledDepartureUtc()),
                               String.valueOf(ride.scheduledArrivalUtc()), ""));
    return key.toString();
  }

  /// For restore().
  @Nullable
  String openKey()
  {
    return mOpenKey;
  }

  void restore(@Nullable String openKey)
  {
    mOpenKey = openKey;
  }

  boolean isOpen(@NonNull JourneysView view, int index)
  {
    return view.selectedByUser && index == view.selected && keyOf(view.journeys[index]).equals(mOpenKey);
  }

  /// Closes with its journey: when it leaves the list, and when it is only the first one again.
  void update(@NonNull JourneysView view)
  {
    if (view.selected >= view.journeys.length || !isOpen(view, view.selected))
      mOpenKey = null;
  }

  /// True when the journey has to be selected.
  boolean onTap(@NonNull JourneysView view, int index)
  {
    final boolean isOpening = index == view.selected && !isOpen(view, index);
    mOpenKey = isOpening ? keyOf(view.journeys[index]) : null;
    return index != view.selected || !view.selectedByUser;
  }
}

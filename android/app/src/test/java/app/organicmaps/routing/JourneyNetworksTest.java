package app.organicmaps.routing;

import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;

import app.organicmaps.sdk.transit.JourneysView;
import app.organicmaps.sdk.transit.JourneysView.Journey;
import app.organicmaps.sdk.transit.JourneysView.Ride;
import app.organicmaps.sdk.transit.JourneysView.Step;
import app.organicmaps.sdk.transit.JourneysView.Walk;
import app.organicmaps.sdk.transit.StopBoard;
import app.organicmaps.sdk.transit.TransitJourneys;
import org.junit.Test;

public class JourneyNetworksTest
{
  private final JourneyNetworks mNetworks = new JourneyNetworks();

  // Each journey takes one ride in each of its networks.
  private static JourneysView view(String[]... journeys)
  {
    final Journey[] list = new Journey[journeys.length];
    for (int i = 0; i < journeys.length; ++i)
    {
      final Step[] steps = new Step[journeys[i].length + 1];
      steps[0] = new Walk(4, 280, false);
      for (int j = 0; j < journeys[i].length; ++j)
        steps[j + 1] = new Ride(journeys[i][j], "B", "", 0, 0, "", "", "", 1, 1000, 1000, 2000, 2000, false, false,
                                false, false, JourneysView.BREAK_NONE);
      list[i] = new Journey(1000, 2000, JourneysView.BREAK_NONE, steps, new StopBoard.Alert[0]);
    }
    return new JourneysView(JourneysView.STATUS_READY, JourneysView.STATUS_READY, true, TransitJourneys.KIND_NOW, 0,
                            list, 0, false, null, false, 0, new StopBoard.Expired[0], new String[0], true, 0);
  }

  private static String[] in(String... networks)
  {
    return networks;
  }

  @Test
  public void otherNetworks()
  {
    assertTrue(mNetworks.update(view(in("tisseo"))));
    assertFalse(mNetworks.update(view(in("tisseo"))));
    assertTrue(mNetworks.update(view(in("lio"))));
    assertTrue(mNetworks.update(view(in("lio"), in("tisseo"))));
    assertTrue(mNetworks.update(view(in("tisseo"))));
  }

  @Test
  public void sameNetworksInOtherJourneys()
  {
    mNetworks.update(view(in("tisseo", "lio")));
    assertFalse(mNetworks.update(view(in("lio"), in("tisseo", "tisseo"))));
  }

  @Test
  public void noJourneyBetweenTwoQuestions()
  {
    mNetworks.update(view(in("tisseo")));
    assertFalse(mNetworks.update(view()));
    assertFalse("a walk", mNetworks.update(view(in())));
    assertFalse(mNetworks.update(view(in("tisseo"))));
    mNetworks.update(view());
    assertTrue(mNetworks.update(view(in("lio"))));
  }
}

package app.organicmaps.widget.placepage.sections;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;

import app.organicmaps.sdk.transit.StopBoard;
import app.organicmaps.sdk.transit.TransitNetwork;
import org.junit.Test;

public class PlacePageTransitFragmentTest
{
  private static StopBoard board(int status, boolean suggestInstall)
  {
    return new StopBoard(status, new StopBoard.Row[0], new StopBoard.Expired[0], new StopBoard.Alert[0], suggestInstall,
                         false, 0);
  }

  @Test
  public void stopWhileTimetablesLoad_hasSectionWithoutContent()
  {
    final StopBoard loading = board(StopBoard.STATUS_NO_NETWORK, false);
    assertTrue(PlacePageTransitFragment.hasSection(loading));
    assertFalse(PlacePageTransitFragment.hasContent(loading));
  }

  @Test
  public void notAStop_hasNoSection()
  {
    assertFalse(PlacePageTransitFragment.hasSection(null));
    assertFalse(PlacePageTransitFragment.hasContent(null));
  }

  private static TransitNetwork network(String id, int state)
  {
    return new TransitNetwork(id, id, "", "", "", new String[0], state, true, false, false, true, 0, 0, new int[0],
                              new int[0]);
  }

  @Test
  public void expiredNetwork_followsItsUpdate()
  {
    final TransitNetwork[] networks = {
        network("a", TransitNetwork.STATE_INSTALLED), network("b", TransitNetwork.STATE_QUEUED),
        network("c", TransitNetwork.STATE_WORKING), network("d", TransitNetwork.STATE_FAILED)};
    assertEquals(PlacePageTransitFragment.UPDATE_IDLE, PlacePageTransitFragment.updateState(networks, "a"));
    assertEquals(PlacePageTransitFragment.UPDATE_WORKING, PlacePageTransitFragment.updateState(networks, "b"));
    assertEquals(PlacePageTransitFragment.UPDATE_WORKING, PlacePageTransitFragment.updateState(networks, "c"));
    assertEquals(PlacePageTransitFragment.UPDATE_FAILED, PlacePageTransitFragment.updateState(networks, "d"));
    assertEquals(PlacePageTransitFragment.UPDATE_IDLE, PlacePageTransitFragment.updateState(networks, "gone"));
  }

  @Test
  public void suggestedNetwork_hasContent()
  {
    assertTrue(PlacePageTransitFragment.hasContent(board(StopBoard.STATUS_NO_NETWORK, true)));
    assertTrue(PlacePageTransitFragment.hasContent(board(StopBoard.STATUS_OK, false)));
  }

  @Test
  public void boardWithOnlyADisruption_hasContent()
  {
    final StopBoard.Alert[] alerts = {new StopBoard.Alert("tisseo", "Works", "Line A interrupted")};
    final StopBoard board = new StopBoard(StopBoard.STATUS_NO_NETWORK, new StopBoard.Row[0], new StopBoard.Expired[0],
                                          alerts, false, false, 0);
    assertTrue(PlacePageTransitFragment.hasContent(board));
  }

  @Test
  public void threeDisruptionsShowUntilExpanded()
  {
    assertEquals(2, PlacePageTransitFragment.shownAlerts(2, false));
    assertEquals(3, PlacePageTransitFragment.shownAlerts(3, false));
    assertEquals(3, PlacePageTransitFragment.shownAlerts(5, false));
    assertEquals(5, PlacePageTransitFragment.shownAlerts(5, true));
  }
}

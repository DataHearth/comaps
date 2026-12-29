package app.organicmaps.routing;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;

import app.organicmaps.sdk.transit.JourneysView;
import app.organicmaps.sdk.transit.JourneysView.Journey;
import app.organicmaps.sdk.transit.JourneysView.Ride;
import app.organicmaps.sdk.transit.JourneysView.Step;
import app.organicmaps.sdk.transit.JourneysView.Walk;
import app.organicmaps.sdk.transit.StopBoard;
import app.organicmaps.sdk.transit.TransitJourneys;
import org.junit.Test;

public class JourneyDetailTest
{
  private final JourneyDetail mDetail = new JourneyDetail();

  private static Ride ride(String line, long departure, long arrival, int stops, long delay)
  {
    return new Ride("tisseo", line, "", 0, 0, "Ramonville", "Jean Jaurès", "Palais", stops, departure + delay,
                    departure, arrival + delay, arrival, delay != 0, delay != 0, false, false, JourneysView.BREAK_NONE);
  }

  private static Journey journey(long departure, long delay)
  {
    return new Journey(departure + delay, departure + 600 + delay, JourneysView.BREAK_NONE,
                       new Step[] {new Walk(1, 70, false), ride("B", departure, departure + 600, 5, delay)},
                       new StopBoard.Alert[0]);
  }

  private static JourneysView view(int selected, boolean selectedByUser, Journey... journeys)
  {
    return new JourneysView(JourneysView.STATUS_READY, JourneysView.STATUS_READY, true, TransitJourneys.KIND_NOW, 0,
                            journeys, selected, selectedByUser, null, true, 0, new StopBoard.Expired[0], new String[0],
                            false, 0);
  }

  private void openFirst()
  {
    mDetail.onTap(view(0, true, journey(1000, 0)), 0);
    assertTrue(mDetail.isOpen(view(0, true, journey(1000, 0)), 0));
  }

  @Test
  public void tapOnTheSelectedRowOpensThenCloses()
  {
    final JourneysView view = view(1, true, journey(1000, 0), journey(2000, 0));
    assertFalse(mDetail.isOpen(view, 1));
    assertFalse("it is selected already", mDetail.onTap(view, 1));
    assertTrue(mDetail.isOpen(view, 1));
    assertFalse(mDetail.isOpen(view, 0));
    mDetail.update(view);
    assertTrue(mDetail.isOpen(view, 1));

    assertFalse(mDetail.onTap(view, 1));
    assertFalse(mDetail.isOpen(view, 1));
    assertNull(mDetail.openKey());
  }

  @Test
  public void tapOnTheRowThatIsSelectedForWantOfAChoice()
  {
    assertTrue("now it is a choice", mDetail.onTap(view(0, false, journey(1000, 0)), 0));
    final JourneysView selected = view(0, true, journey(1000, 0));
    mDetail.update(selected);
    assertTrue(mDetail.isOpen(selected, 0));
  }

  @Test
  public void tapOnAnotherRowSelectsItAndCloses()
  {
    openFirst();
    assertTrue(mDetail.onTap(view(0, true, journey(1000, 0), journey(2000, 0)), 1));
    final JourneysView selected = view(1, true, journey(1000, 0), journey(2000, 0));
    mDetail.update(selected);
    assertFalse(mDetail.isOpen(selected, 0));
    assertFalse(mDetail.isOpen(selected, 1));
    assertNull(mDetail.openKey());
  }

  @Test
  public void staysOpenWithNewDelaysAndAtAnotherPlace()
  {
    openFirst();
    final JourneysView refreshed = view(1, true, journey(900, 0), journey(1000, 120), journey(2000, 0));
    mDetail.update(refreshed);
    assertFalse(mDetail.isOpen(refreshed, 0));
    assertTrue(mDetail.isOpen(refreshed, 1));
  }

  @Test
  public void closesWithTheJourney()
  {
    openFirst();
    mDetail.update(view(0, false, journey(2000, 0)));
    assertNull(mDetail.openKey());
    mDetail.update(view(0, true, journey(1000, 0)));
    assertFalse("it does not come back", mDetail.isOpen(view(0, true, journey(1000, 0)), 0));

    openFirst();
    mDetail.update(view(0, false));
    assertNull(mDetail.openKey());
  }

  /// Another time was chosen: the same journey may be the first of the new answer.
  @Test
  public void closesWhenTheJourneyIsNoLongerThatOfTheUser()
  {
    openFirst();
    final JourneysView released = view(0, false, journey(1000, 0), journey(2000, 0));
    mDetail.update(released);
    assertFalse(mDetail.isOpen(released, 0));
    assertNull(mDetail.openKey());
  }

  @Test
  public void restored()
  {
    openFirst();
    final JourneyDetail other = new JourneyDetail();
    other.restore(mDetail.openKey());
    final JourneysView view = view(0, true, journey(1000, 60));
    other.update(view);
    assertTrue(other.isOpen(view, 0));
  }

  @Test
  public void keys()
  {
    final String key = JourneyDetail.keyOf(journey(1000, 0));
    assertEquals(key, JourneyDetail.keyOf(journey(1000, 180)));
    assertNotEquals(key, JourneyDetail.keyOf(journey(1060, 0)));
    // Two quays with the same name.
    assertNotEquals(key,
                    JourneyDetail.keyOf(new Journey(1000, 1600, JourneysView.BREAK_NONE,
                                                    new Step[] {ride("B", 1000, 1600, 6, 0)}, new StopBoard.Alert[0])));
    assertNotEquals(key,
                    JourneyDetail.keyOf(new Journey(1000, 1600, JourneysView.BREAK_NONE,
                                                    new Step[] {ride("B", 1000, 1660, 5, 0)}, new StopBoard.Alert[0])));
    assertNotEquals(key,
                    JourneyDetail.keyOf(new Journey(1000, 1600, JourneysView.BREAK_NONE,
                                                    new Step[] {ride("A", 1000, 1600, 5, 0)}, new StopBoard.Alert[0])));
    assertNotEquals(
        key, JourneyDetail.keyOf(new Journey(1000, 2600, JourneysView.BREAK_NONE,
                                             new Step[] {ride("B", 1000, 1600, 5, 0), ride("A", 2000, 2600, 5, 0)},
                                             new StopBoard.Alert[0])));
    // The walks are not part of it: they may be computed again.
    assertEquals(key,
                 JourneyDetail.keyOf(new Journey(1000, 1600, JourneysView.BREAK_NONE,
                                                 new Step[] {ride("B", 1000, 1600, 5, 0)}, new StopBoard.Alert[0])));
  }
}

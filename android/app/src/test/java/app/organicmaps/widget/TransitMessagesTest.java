package app.organicmaps.widget;

import static org.junit.Assert.assertEquals;

import app.organicmaps.sdk.transit.TransitNetwork;
import org.junit.Test;

public class TransitMessagesTest
{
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
    assertEquals(TransitMessages.UPDATE_IDLE, TransitMessages.updateState(networks, "a"));
    assertEquals(TransitMessages.UPDATE_WORKING, TransitMessages.updateState(networks, "b"));
    assertEquals(TransitMessages.UPDATE_WORKING, TransitMessages.updateState(networks, "c"));
    assertEquals(TransitMessages.UPDATE_FAILED, TransitMessages.updateState(networks, "d"));
    assertEquals(TransitMessages.UPDATE_IDLE, TransitMessages.updateState(networks, "gone"));
  }
}

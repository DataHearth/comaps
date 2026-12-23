package app.organicmaps.settings;

import static org.junit.Assert.assertEquals;

import app.organicmaps.R;
import app.organicmaps.sdk.transit.TransitNetwork;
import org.junit.Test;

public class TransitNetworksAdapterTest
{
  @Test
  public void noClosedFeed_noRealtimeLine()
  {
    assertEquals(0, TransitNetworksAdapter.realtimeStatus(new int[0]));
  }

  @Test
  public void worstKeyStateWins()
  {
    assertEquals(R.string.transit_realtime_key_required, TransitNetworksAdapter.realtimeStatus(new int[] {
                                                             TransitNetwork.KEY_SAVED, TransitNetwork.KEY_REQUIRED}));
    assertEquals(R.string.transit_realtime_key_refused, TransitNetworksAdapter.realtimeStatus(new int[] {
                                                            TransitNetwork.KEY_REQUIRED, TransitNetwork.KEY_REFUSED}));
    assertEquals(R.string.transit_realtime_key_saved,
                 TransitNetworksAdapter.realtimeStatus(new int[] {TransitNetwork.KEY_SAVED}));
  }
}

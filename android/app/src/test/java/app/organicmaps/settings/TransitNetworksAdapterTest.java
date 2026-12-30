package app.organicmaps.settings;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;

import app.organicmaps.R;
import app.organicmaps.sdk.transit.TransitNetwork;
import java.util.Locale;
import java.util.Map;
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

  private static final Map<String, String> MAP_NAMES =
      Map.of("Midi", "Haute-Garonne", "Ain", "Ain", "Oise", "Val-d'Oise");

  private static TransitNetwork network(String id, String name, String url, boolean custom, String... maps)
  {
    return new TransitNetwork(id, name, "", "", url, maps, TransitNetwork.STATE_NOT_INSTALLED, false, custom, false,
                              false, 0, 0, new int[0], new int[0]);
  }

  private static boolean matches(TransitNetwork network, String query)
  {
    return TransitNetworksAdapter.matches(
        network, query, MAP_NAMES::get,
        (text, part) -> text.toLowerCase(Locale.ROOT).contains(part.toLowerCase(Locale.ROOT)));
  }

  @Test
  public void searchFindsNetworksByMapName()
  {
    final TransitNetwork tisseo = network("tisseo-gtfs", "Tisséo", "", false, "Midi");
    assertTrue(matches(tisseo, "Haute-Garonne"));
    assertTrue(matches(tisseo, "haute garonne"));
    assertTrue(matches(tisseo, "garo"));
    assertFalse(matches(tisseo, "Ain"));

    final TransitNetwork severalMaps = network("regional", "Regional", "", false, "Midi", "Oise");
    assertTrue(matches(severalMaps, "garonne"));
    assertTrue(matches(severalMaps, "val d oise"));
  }

  @Test
  public void searchFindsNetworksByNameAndDataset()
  {
    final TransitNetwork agen = network("agen-gtfs-urbain", "KEOLIS", "https://data.example/agen", false, "Midi");
    assertTrue(matches(agen, "keolis"));
    assertTrue(matches(agen, "agen"));
    assertTrue(matches(agen, "keolis garonne"));
    assertFalse(matches(agen, "keolis ain"));
    // The address shows only on the networks added by hand.
    assertFalse(matches(agen, "example"));
    assertTrue(matches(network("1", "Mine", "https://data.example/mine", true), "example"));
  }

  @Test
  public void searchMatchesOnlyTheStartOfWords()
  {
    final TransitNetwork train = network("train", "Train", "", false, "Midi");
    assertFalse(matches(train, "ain"));
    assertTrue(matches(network("tub", "TUB", "", false, "Ain"), "ain"));
  }

  @Test
  public void searchWithoutWordsKeepsEverything()
  {
    final TransitNetwork tisseo = network("tisseo-gtfs", "Tisséo", "", false, "Midi");
    assertTrue(matches(tisseo, ""));
    assertTrue(matches(tisseo, " - "));
  }
}

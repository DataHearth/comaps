package app.organicmaps.settings;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;

import app.organicmaps.MemoryPreferences;
import app.organicmaps.sdk.transit.TransitNetwork;
import java.util.ArrayList;
import java.util.HashSet;
import java.util.List;
import java.util.Set;
import org.junit.Test;

public class TransitRealtimeSettingsTest
{
  private static final class Core implements TransitRealtimeSettings.Core
  {
    final List<String> calls = new ArrayList<>();

    @Override
    public void setPolicy(boolean enabled, boolean saveData)
    {
      calls.add("policy " + enabled + " " + saveData);
    }

    @Override
    public void setKey(String networkId, int access, String user, String secret)
    {
      calls.add("key " + networkId + " " + access + " " + user + " " + secret);
    }
  }

  private final MemoryPreferences mPrefs = new MemoryPreferences();
  private final Core mCore = new Core();
  private final TransitRealtimeSettings mSettings = new TransitRealtimeSettings(mPrefs, mCore);

  @Test
  public void defaultsAreOn()
  {
    assertTrue(mSettings.isEnabled());
    assertTrue(mSettings.isSaveData());
  }

  @Test
  public void policyIsStoredAndPushed()
  {
    mSettings.setEnabled(false);
    assertFalse(mSettings.isEnabled());
    assertTrue(mSettings.isSaveData());
    mSettings.setSaveData(false);
    assertFalse(new TransitRealtimeSettings(mPrefs, mCore).isSaveData());
    assertEquals(List.of("policy false true", "policy false false"), mCore.calls);
  }

  @Test
  public void keyIsStoredAndPushed()
  {
    mSettings.setKey("cts", TransitNetwork.ACCESS_BASIC, "me", "p&ss= +");
    assertEquals("me", mSettings.getUser("cts", TransitNetwork.ACCESS_BASIC));
    assertEquals("p&ss= +", mSettings.getSecret("cts", TransitNetwork.ACCESS_BASIC));
    assertEquals("", mSettings.getSecret("cts", TransitNetwork.ACCESS_QUERY));
    assertEquals(List.of("key cts 1 me p&ss= +"), mCore.calls);
  }

  @Test
  public void clearKeyErasesAndPushesAnEmptyKey()
  {
    mSettings.setKey("naolib", TransitNetwork.ACCESS_QUERY, "", "k");
    mSettings.clearKey("naolib", TransitNetwork.ACCESS_QUERY);
    assertEquals("", mSettings.getSecret("naolib", TransitNetwork.ACCESS_QUERY));
    assertTrue(mPrefs.mValues.isEmpty());
    assertEquals("key naolib 3  ", mCore.calls.get(1));
  }

  @Test
  public void networksAndAccessesHaveTheirOwnKeys()
  {
    mSettings.setKey("a", TransitNetwork.ACCESS_HEADER, "", "a-header");
    mSettings.setKey("a", TransitNetwork.ACCESS_QUERY, "", "a-query");
    mSettings.setKey("b", TransitNetwork.ACCESS_HEADER, "", "b-header");
    mSettings.setKey("a.b", TransitNetwork.ACCESS_BASIC, "u", "ab-basic");
    assertEquals("a-header", mSettings.getSecret("a", TransitNetwork.ACCESS_HEADER));
    assertEquals("a-query", mSettings.getSecret("a", TransitNetwork.ACCESS_QUERY));
    assertEquals("b-header", mSettings.getSecret("b", TransitNetwork.ACCESS_HEADER));
    assertEquals("ab-basic", mSettings.getSecret("a.b", TransitNetwork.ACCESS_BASIC));
    assertEquals("", mSettings.getUser("a", TransitNetwork.ACCESS_BASIC));
  }

  @Test
  public void pushAllSendsPolicyAndEveryKey()
  {
    mSettings.setSaveData(false);
    mSettings.setKey("a:1", TransitNetwork.ACCESS_BASIC, "u", "s");
    mSettings.setKey("b", TransitNetwork.ACCESS_QUERY, "", "k");
    mCore.calls.clear();
    mSettings.pushAll();
    assertEquals("policy true false", mCore.calls.get(0));
    assertEquals(Set.of("key a:1 1 u s", "key b 3  k"), new HashSet<>(mCore.calls.subList(1, mCore.calls.size())));
    assertEquals(3, mCore.calls.size());
  }
}

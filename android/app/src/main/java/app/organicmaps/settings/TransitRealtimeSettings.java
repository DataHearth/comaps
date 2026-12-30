package app.organicmaps.settings;

import android.content.Context;
import android.content.SharedPreferences;
import androidx.annotation.NonNull;
import app.organicmaps.sdk.transit.TransitNetworks;
import java.util.Map;

/// Real-time switches and feed keys. Keys live in their own private preferences file: settings.ini is backed up to
/// the cloud and the default preferences file is not the place for secrets either.
public final class TransitRealtimeSettings
{
  interface Core
  {
    void setPolicy(boolean enabled, boolean saveData);
    void setKey(@NonNull String networkId, int access, @NonNull String user, @NonNull String secret);
  }

  private static final String FILE = "transit_realtime";
  private static final String ENABLED = "enabled";
  private static final String SAVE_DATA = "save_data";
  private static final String USER = "user:";
  private static final String SECRET = "secret:";

  private static final Core NATIVE_CORE = new Core() {
    @Override
    public void setPolicy(boolean enabled, boolean saveData)
    {
      TransitNetworks.nativeSetRealtimePolicy(enabled, saveData);
    }

    @Override
    public void setKey(@NonNull String networkId, int access, @NonNull String user, @NonNull String secret)
    {
      TransitNetworks.nativeSetRealtimeKey(networkId, access, user, secret);
    }
  };

  @NonNull
  private final SharedPreferences mPrefs;
  @NonNull
  private final Core mCore;

  TransitRealtimeSettings(@NonNull SharedPreferences prefs, @NonNull Core core)
  {
    mPrefs = prefs;
    mCore = core;
  }

  @NonNull
  public static TransitRealtimeSettings of(@NonNull Context context)
  {
    return new TransitRealtimeSettings(context.getSharedPreferences(FILE, Context.MODE_PRIVATE), NATIVE_CORE);
  }

  /// Gives the core the stored switches and keys; call once the core is initialised.
  public static void push(@NonNull Context context)
  {
    of(context).pushAll();
  }

  void pushAll()
  {
    mCore.setPolicy(isEnabled(), isSaveData());
    for (Map.Entry<String, ?> entry : mPrefs.getAll().entrySet())
    {
      final String name = entry.getKey();
      if (!name.startsWith(SECRET))
        continue;
      final String accessAndId = name.substring(SECRET.length());
      final int colon = accessAndId.indexOf(':');
      if (colon <= 0)
        continue;
      final int access;
      try
      {
        access = Integer.parseInt(accessAndId.substring(0, colon));
      }
      catch (NumberFormatException e)
      {
        continue;
      }
      final String networkId = accessAndId.substring(colon + 1);
      mCore.setKey(networkId, access, getUser(networkId, access), String.valueOf(entry.getValue()));
    }
  }

  public boolean isEnabled()
  {
    return mPrefs.getBoolean(ENABLED, true);
  }

  public void setEnabled(boolean enabled)
  {
    mPrefs.edit().putBoolean(ENABLED, enabled).apply();
    mCore.setPolicy(enabled, isSaveData());
  }

  public boolean isSaveData()
  {
    return mPrefs.getBoolean(SAVE_DATA, true);
  }

  public void setSaveData(boolean saveData)
  {
    mPrefs.edit().putBoolean(SAVE_DATA, saveData).apply();
    mCore.setPolicy(isEnabled(), saveData);
  }

  @NonNull
  public String getUser(@NonNull String networkId, int access)
  {
    return mPrefs.getString(name(USER, networkId, access), "");
  }

  @NonNull
  public String getSecret(@NonNull String networkId, int access)
  {
    return mPrefs.getString(name(SECRET, networkId, access), "");
  }

  /// An empty |secret| erases the key.
  public void setKey(@NonNull String networkId, int access, @NonNull String user, @NonNull String secret)
  {
    if (secret.isEmpty())
    {
      clearKey(networkId, access);
      return;
    }
    mPrefs.edit()
        .putString(name(USER, networkId, access), user)
        .putString(name(SECRET, networkId, access), secret)
        .apply();
    mCore.setKey(networkId, access, user, secret);
  }

  public void clearKey(@NonNull String networkId, int access)
  {
    mPrefs.edit().remove(name(USER, networkId, access)).remove(name(SECRET, networkId, access)).apply();
    mCore.setKey(networkId, access, "", "");
  }

  // The access comes first: it never contains ':', so the network id after it can be anything.
  @NonNull
  private static String name(@NonNull String prefix, @NonNull String networkId, int access)
  {
    return prefix + access + ':' + networkId;
  }
}

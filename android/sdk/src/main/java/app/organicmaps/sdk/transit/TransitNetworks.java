package app.organicmaps.sdk.transit;

import androidx.annotation.Keep;
import androidx.annotation.NonNull;
import androidx.annotation.Nullable;
import java.util.concurrent.CopyOnWriteArrayList;

public final class TransitNetworks
{
  public interface Listener
  {
    @Keep
    void onNetworksChanged();
  }

  private static final CopyOnWriteArrayList<Listener> sListeners = new CopyOnWriteArrayList<>();
  private static final Listener sNativeListener = () ->
  {
    for (Listener listener : sListeners)
      listener.onNetworksChanged();
  };

  private TransitNetworks() {}

  public static synchronized void addListener(@NonNull Listener listener)
  {
    sListeners.add(listener);
    if (sListeners.size() == 1)
      nativeSetListener(sNativeListener);
  }

  public static synchronized void removeListener(@NonNull Listener listener)
  {
    if (sListeners.remove(listener) && sListeners.isEmpty())
      nativeSetListener(null);
  }

  @NonNull
  public static native TransitNetwork[] nativeGetNetworks();
  public static native boolean nativeHasSuggestionsFor(@NonNull String countryId);
  public static native void nativeInstall(@NonNull String id);
  public static native void nativeUpdate(@NonNull String id);
  public static native void nativeRemove(@NonNull String id);
  /// An empty name gives the network back the name of its feed.
  public static native void nativeRename(@NonNull String id, @NonNull String name);
  /// Names of the networks removed along with deleted maps since the last call.
  @NonNull
  public static native String[] nativeTakeRemovedWithMaps();
  public static native void nativeAddCustom(@NonNull String gtfsUrl);
  public static native int nativeCheckUpdatesSync();
  public static native void nativeSetRealtimePolicy(boolean enabled, boolean saveData);
  /// |access| is one of TransitNetwork.ACCESS_*; an empty |secret| erases the key.
  public static native void nativeSetRealtimeKey(@NonNull String networkId, int access, @NonNull String user,
                                                 @NonNull String secret);
  private static native void nativeSetListener(@Nullable Listener listener);
}

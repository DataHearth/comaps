package app.organicmaps.sdk.transit;

import androidx.annotation.Keep;
import androidx.annotation.NonNull;
import androidx.annotation.Nullable;

public final class TransitNetworks
{
  public interface Listener
  {
    @Keep
    void onNetworksChanged();
  }

  private TransitNetworks() {}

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
  public static native void nativeSetListener(@Nullable Listener listener);
}

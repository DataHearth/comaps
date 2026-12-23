package app.organicmaps.sdk.transit;

import androidx.annotation.Keep;
import androidx.annotation.NonNull;

// Created by native code.
public final class TransitNetwork
{
  public static final int STATE_NOT_INSTALLED = 0;
  public static final int STATE_QUEUED = 1;
  public static final int STATE_WORKING = 2;
  public static final int STATE_INSTALLED = 3;
  public static final int STATE_FAILED = 4;

  // Ordinals of timetable::RealtimeFeed::Access; Open never comes with a key.
  public static final int ACCESS_BASIC = 1;
  public static final int ACCESS_HEADER = 2;
  public static final int ACCESS_QUERY = 3;

  // Ordinals of TransitRealtime::KeyState.
  public static final int KEY_REQUIRED = 0;
  public static final int KEY_SAVED = 1;
  public static final int KEY_REFUSED = 2;

  @NonNull
  public final String id;
  @NonNull
  public final String name;
  @NonNull
  public final String license;
  @NonNull
  public final String licenseUrl;
  @NonNull
  public final String url;
  // Maps on the device that the network serves.
  @NonNull
  public final String[] localMaps;
  public final int state;
  // Stays true while an installed network is being updated or after its update failed.
  public final boolean installed;
  public final boolean custom;
  public final boolean suggested;
  public final boolean expired;
  // Days since 1970-01-01; meaningful only when installed.
  public final int validToDays;
  // Ordinal of timetable::InstallStatus for the last operation.
  public final int lastStatus;
  // One entry per closed access type of the network's real-time feeds, with the state of its key at the same index.
  @NonNull
  public final int[] realtimeAccess;
  @NonNull
  public final int[] realtimeKeyState;

  @Keep
  public TransitNetwork(@NonNull String id, @NonNull String name, @NonNull String license, @NonNull String licenseUrl,
                        @NonNull String url, @NonNull String[] localMaps, int state, boolean installed, boolean custom,
                        boolean suggested, boolean expired, int validToDays, int lastStatus,
                        @NonNull int[] realtimeAccess, @NonNull int[] realtimeKeyState)
  {
    this.id = id;
    this.name = name;
    this.license = license;
    this.licenseUrl = licenseUrl;
    this.url = url;
    this.localMaps = localMaps;
    this.state = state;
    this.installed = installed;
    this.custom = custom;
    this.suggested = suggested;
    this.expired = expired;
    this.validToDays = validToDays;
    this.lastStatus = lastStatus;
    this.realtimeAccess = realtimeAccess;
    this.realtimeKeyState = realtimeKeyState;
  }
}

package app.organicmaps.settings;

import android.app.Activity;
import android.content.Intent;
import android.os.Bundle;
import android.text.TextUtils;
import androidx.annotation.NonNull;
import androidx.annotation.Nullable;
import androidx.fragment.app.Fragment;
import androidx.preference.Preference;
import androidx.preference.PreferenceFragmentCompat;
import androidx.preference.PreferenceScreen;
import app.organicmaps.R;
import app.organicmaps.base.BaseToolbarActivity;

public class SettingsActivity
    extends BaseToolbarActivity implements PreferenceFragmentCompat.OnPreferenceStartFragmentCallback,
                                           PreferenceFragmentCompat.OnPreferenceStartScreenCallback
{
  private static final String EXTRA_OPEN_TRANSIT_NETWORKS = "open_transit_networks";
  private static final String EXTRA_TRANSIT_MAP = "transit_map";

  /// map is the country id of the map whose networks the list opens on.
  public static void openTransitNetworks(@NonNull Activity activity, @Nullable String map)
  {
    final Intent intent = new Intent(activity, SettingsActivity.class);
    intent.putExtra(EXTRA_OPEN_TRANSIT_NETWORKS, true);
    intent.putExtra(EXTRA_TRANSIT_MAP, map);
    activity.startActivity(intent);
  }

  @Override
  protected void onSafeCreate(@Nullable Bundle savedInstanceState)
  {
    super.onSafeCreate(savedInstanceState);
    if (savedInstanceState == null && getIntent().getBooleanExtra(EXTRA_OPEN_TRANSIT_NETWORKS, false))
    {
      final Bundle args = new Bundle();
      args.putString(TransitNetworksFragment.ARG_MAP, getIntent().getStringExtra(EXTRA_TRANSIT_MAP));
      stackFragment(TransitNetworksFragment.class, getString(R.string.transit_networks), args);
    }
  }

  @Override
  protected int getToolbarTitle()
  {
    return R.string.settings;
  }

  @Override
  protected int getContentLayoutResId()
  {
    return R.layout.activity_settings;
  }

  @Override
  protected Class<? extends Fragment> getFragmentClass()
  {
    return SettingsPrefsFragment.class;
  }

  @Override
  @SuppressWarnings("unchecked")
  public boolean onPreferenceStartFragment(PreferenceFragmentCompat caller, Preference pref)
  {
    String title = TextUtils.isEmpty(pref.getTitle()) ? null : pref.getTitle().toString();
    try
    {
      Class<? extends Fragment> fragment = (Class<? extends Fragment>) Class.forName(pref.getFragment());
      stackFragment(fragment, title, pref.getExtras());
    }
    catch (ClassNotFoundException e)
    {
      e.printStackTrace();
    }
    return true;
  }

  @Override
  public boolean onPreferenceStartScreen(PreferenceFragmentCompat preferenceFragmentCompat,
                                         PreferenceScreen preferenceScreen)
  {
    Bundle args = new Bundle();
    args.putString(PreferenceFragmentCompat.ARG_PREFERENCE_ROOT, preferenceScreen.getKey());
    stackFragment(SettingsPrefsFragment.class, preferenceScreen.getTitle().toString(), args);
    return true;
  }
}

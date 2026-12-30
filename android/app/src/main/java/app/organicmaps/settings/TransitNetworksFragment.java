package app.organicmaps.settings;

import android.os.Bundle;
import android.view.View;
import android.view.inputmethod.EditorInfo;
import androidx.annotation.Keep;
import androidx.annotation.NonNull;
import androidx.annotation.Nullable;
import androidx.recyclerview.widget.LinearLayoutManager;
import androidx.recyclerview.widget.RecyclerView;
import app.organicmaps.R;
import app.organicmaps.sdk.transit.TransitNetwork;
import app.organicmaps.sdk.transit.TransitNetworks;
import app.organicmaps.sdk.util.StringUtils;
import app.organicmaps.sdk.util.concurrency.UiThread;
import app.organicmaps.util.InputUtils;
import app.organicmaps.util.Utils;
import com.google.android.material.dialog.MaterialAlertDialogBuilder;
import com.google.android.material.textfield.TextInputEditText;

@Keep
public class TransitNetworksFragment extends BaseSettingsFragment implements TransitNetworks.Listener
{
  private static final String SOURCES_URL = "https://transitous.org/sources/";
  /// Country id of the map whose networks the list opens on.
  static final String ARG_MAP = "map";

  private TransitNetworksAdapter mAdapter;
  private TransitRealtimeSettings mRealtimeSettings;
  private LinearLayoutManager mLayoutManager;
  @Nullable
  private String mMapToShow;

  @Override
  protected int getLayoutRes()
  {
    return R.layout.fragment_transit_networks;
  }

  @Override
  public void onViewCreated(@NonNull View view, @Nullable Bundle savedInstanceState)
  {
    super.onViewCreated(view, savedInstanceState);
    mRealtimeSettings = TransitRealtimeSettings.of(requireContext());
    mAdapter = new TransitNetworksAdapter(new TransitNetworksAdapter.Callbacks() {
      @Override
      public void onInstall(@NonNull TransitNetwork network)
      {
        TransitNetworks.nativeInstall(network.id);
      }

      @Override
      public void onUpdate(@NonNull TransitNetwork network)
      {
        TransitNetworks.nativeUpdate(network.id);
      }

      @Override
      public void onRemove(@NonNull TransitNetwork network)
      {
        confirmRemove(network);
      }

      @Override
      public void onRename(@NonNull TransitNetwork network)
      {
        showRenameDialog(network);
      }

      @Override
      public void onOpenLicense(@NonNull TransitNetwork network)
      {
        Utils.openUrl(requireContext(), network.licenseUrl);
      }

      @Override
      public void onAddCustom()
      {
        showAddCustomDialog();
      }

      @Override
      public void onOpenCatalogue()
      {
        Utils.openUrl(requireContext(), SOURCES_URL);
      }

      @Override
      public void onRealtimeEnabled(boolean enabled)
      {
        mRealtimeSettings.setEnabled(enabled);
        showRealtimeSettings();
      }

      @Override
      public void onSaveData(boolean saveData)
      {
        mRealtimeSettings.setSaveData(saveData);
        showRealtimeSettings();
      }

      @Override
      public void onEditKey(@NonNull TransitNetwork network)
      {
        showKeyDialog(network);
      }
    });
    showRealtimeSettings();
    final RecyclerView recycler = view.findViewById(R.id.recycler);
    mLayoutManager = new LinearLayoutManager(requireContext());
    recycler.setLayoutManager(mLayoutManager);
    if (savedInstanceState == null && getArguments() != null)
      mMapToShow = getArguments().getString(ARG_MAP);
    recycler.setAdapter(mAdapter);

    final TextInputEditText query = view.findViewById(R.id.query);
    query.addTextChangedListener(new StringUtils.SimpleTextWatcher() {
      @Override
      public void onTextChanged(CharSequence s, int start, int before, int count)
      {
        mAdapter.setQuery(s.toString());
        mLayoutManager.scrollToPosition(0);
      }
    });
    query.setOnEditorActionListener((v, actionId, event) -> {
      InputUtils.hideKeyboard(v);
      return true;
    });
    recycler.addOnScrollListener(new RecyclerView.OnScrollListener() {
      @Override
      public void onScrollStateChanged(@NonNull RecyclerView recyclerView, int newState)
      {
        if (newState == RecyclerView.SCROLL_STATE_DRAGGING)
          InputUtils.hideKeyboard(recyclerView);
      }
    });
  }

  @Override
  public void onStart()
  {
    super.onStart();
    TransitNetworks.addListener(this);
    reload();
  }

  @Override
  public void onStop()
  {
    TransitNetworks.removeListener(this);
    super.onStop();
  }

  @Override
  public void onNetworksChanged()
  {
    UiThread.run(this::reload);
  }

  private void reload()
  {
    if (mAdapter == null || !isAdded())
      return;
    mAdapter.setNetworks(TransitNetworks.nativeGetNetworks());
    if (mMapToShow == null)
      return;
    final int position = mAdapter.positionOfMap(mMapToShow);
    mMapToShow = null;
    if (position != RecyclerView.NO_POSITION)
      mLayoutManager.scrollToPositionWithOffset(position, 0);
  }

  private void showRealtimeSettings()
  {
    mAdapter.setRealtimeSettings(mRealtimeSettings.isEnabled(), mRealtimeSettings.isSaveData());
  }

  private void showKeyDialog(@NonNull TransitNetwork network)
  {
    final View root = requireActivity().getLayoutInflater().inflate(R.layout.dialog_transit_key, null);
    final View getKey = root.findViewById(R.id.get_key);
    getKey.setVisibility(network.licenseUrl.isEmpty() ? View.GONE : View.VISIBLE);
    getKey.setOnClickListener(v -> Utils.openUrl(requireContext(), network.licenseUrl));

    final TextInputEditText basicUser = root.findViewById(R.id.basic_user);
    final TextInputEditText basicPassword = root.findViewById(R.id.basic_password);
    final TextInputEditText headerKey = root.findViewById(R.id.header_key);
    final TextInputEditText queryKey = root.findViewById(R.id.query_key);
    root.findViewById(R.id.basic).setVisibility(View.GONE);
    root.findViewById(R.id.header).setVisibility(View.GONE);
    root.findViewById(R.id.query).setVisibility(View.GONE);

    boolean hasKey = false;
    for (int access : network.realtimeAccess)
    {
      final String secret = mRealtimeSettings.getSecret(network.id, access);
      hasKey |= !secret.isEmpty();
      switch (access)
      {
      case TransitNetwork.ACCESS_BASIC:
        root.findViewById(R.id.basic).setVisibility(View.VISIBLE);
        basicUser.setText(mRealtimeSettings.getUser(network.id, access));
        basicPassword.setText(secret);
        break;
      case TransitNetwork.ACCESS_HEADER:
        root.findViewById(R.id.header).setVisibility(View.VISIBLE);
        headerKey.setText(secret);
        break;
      case TransitNetwork.ACCESS_QUERY:
        root.findViewById(R.id.query).setVisibility(View.VISIBLE);
        queryKey.setText(secret);
        break;
      }
    }

    final MaterialAlertDialogBuilder builder =
        new MaterialAlertDialogBuilder(requireActivity())
            .setTitle(getString(R.string.transit_realtime_key_title, network.name))
            .setView(root)
            .setNegativeButton(R.string.cancel, null)
            .setPositiveButton(R.string.save, (dialog, which) -> {
              for (int access : network.realtimeAccess)
              {
                switch (access)
                {
                case TransitNetwork.ACCESS_BASIC:
                  mRealtimeSettings.setKey(network.id, access, text(basicUser), text(basicPassword));
                  break;
                case TransitNetwork.ACCESS_HEADER:
                  mRealtimeSettings.setKey(network.id, access, "", text(headerKey));
                  break;
                case TransitNetwork.ACCESS_QUERY:
                  mRealtimeSettings.setKey(network.id, access, "", text(queryKey));
                  break;
                }
              }
            });
    if (hasKey)
      builder.setNeutralButton(R.string.transit_realtime_key_erase, (dialog, which) -> {
        for (int access : network.realtimeAccess)
          mRealtimeSettings.clearKey(network.id, access);
      });
    builder.show();
  }

  @NonNull
  private static String text(@NonNull TextInputEditText input)
  {
    return String.valueOf(input.getText()).trim();
  }

  private void confirmRemove(@NonNull TransitNetwork network)
  {
    new MaterialAlertDialogBuilder(requireActivity())
        .setMessage(getString(R.string.transit_network_remove_confirm, network.name))
        .setNegativeButton(R.string.cancel, null)
        .setPositiveButton(R.string.transit_network_remove, (dialog, which) -> TransitNetworks.nativeRemove(network.id))
        .show();
  }

  private void showRenameDialog(@NonNull TransitNetwork network)
  {
    final View root = requireActivity().getLayoutInflater().inflate(R.layout.dialog_edit_text, null);
    final TextInputEditText input = root.findViewById(R.id.et__input);
    input.setInputType(EditorInfo.TYPE_CLASS_TEXT | EditorInfo.TYPE_TEXT_FLAG_CAP_SENTENCES);
    input.setText(network.name);
    input.setHint(R.string.transit_network_rename_hint);
    new MaterialAlertDialogBuilder(requireActivity())
        .setTitle(R.string.transit_network_rename)
        .setView(root)
        .setNegativeButton(R.string.cancel, null)
        .setPositiveButton(
            R.string.ok,
            (dialog, which) -> TransitNetworks.nativeRename(network.id, String.valueOf(input.getText()).trim()))
        .show();
  }

  private void showAddCustomDialog()
  {
    final View root = requireActivity().getLayoutInflater().inflate(R.layout.dialog_edit_text, null);
    final TextInputEditText input = root.findViewById(R.id.et__input);
    input.setInputType(EditorInfo.TYPE_CLASS_TEXT | EditorInfo.TYPE_TEXT_VARIATION_URI);
    input.setHint(R.string.transit_network_add_custom_hint);
    new MaterialAlertDialogBuilder(requireActivity())
        .setTitle(R.string.transit_network_add_custom)
        .setView(root)
        .setNegativeButton(R.string.cancel, null)
        .setPositiveButton(R.string.transit_network_add,
                           (dialog, which) -> TransitNetworks.nativeAddCustom(String.valueOf(input.getText()).trim()))
        .show();
  }
}

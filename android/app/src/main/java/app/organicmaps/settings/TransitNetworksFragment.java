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
import app.organicmaps.sdk.util.concurrency.UiThread;
import app.organicmaps.util.Utils;
import com.google.android.material.dialog.MaterialAlertDialogBuilder;
import com.google.android.material.textfield.TextInputEditText;

@Keep
public class TransitNetworksFragment extends BaseSettingsFragment implements TransitNetworks.Listener
{
  private static final String SOURCES_URL = "https://transitous.org/sources/";

  private TransitNetworksAdapter mAdapter;

  @Override
  protected int getLayoutRes()
  {
    return R.layout.fragment_transit_networks;
  }

  @Override
  public void onViewCreated(@NonNull View view, @Nullable Bundle savedInstanceState)
  {
    super.onViewCreated(view, savedInstanceState);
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
    });
    final RecyclerView recycler = view.findViewById(R.id.recycler);
    recycler.setLayoutManager(new LinearLayoutManager(requireContext()));
    recycler.setAdapter(mAdapter);
  }

  @Override
  public void onStart()
  {
    super.onStart();
    TransitNetworks.nativeSetListener(this);
    reload();
  }

  @Override
  public void onStop()
  {
    TransitNetworks.nativeSetListener(null);
    super.onStop();
  }

  @Override
  public void onNetworksChanged()
  {
    UiThread.run(this::reload);
  }

  private void reload()
  {
    if (mAdapter != null && isAdded())
      mAdapter.setNetworks(TransitNetworks.nativeGetNetworks());
  }

  private void confirmRemove(@NonNull TransitNetwork network)
  {
    new MaterialAlertDialogBuilder(requireActivity())
        .setMessage(getString(R.string.transit_network_remove_confirm, network.name))
        .setNegativeButton(R.string.cancel, null)
        .setPositiveButton(R.string.transit_network_remove, (dialog, which) -> TransitNetworks.nativeRemove(network.id))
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

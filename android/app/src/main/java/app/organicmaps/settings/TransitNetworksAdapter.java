package app.organicmaps.settings;

import android.content.Context;
import android.text.format.DateFormat;
import android.view.LayoutInflater;
import android.view.View;
import android.view.ViewGroup;
import android.widget.PopupMenu;
import android.widget.TextView;
import androidx.annotation.NonNull;
import androidx.annotation.StringRes;
import androidx.core.widget.TextViewCompat;
import androidx.recyclerview.widget.RecyclerView;
import app.organicmaps.R;
import app.organicmaps.sdk.transit.TransitNetwork;
import com.google.android.material.color.MaterialColors;
import com.google.android.material.progressindicator.CircularProgressIndicator;
import java.util.ArrayList;
import java.util.List;
import java.util.TimeZone;
import java.util.concurrent.TimeUnit;

class TransitNetworksAdapter extends RecyclerView.Adapter<RecyclerView.ViewHolder>
{
  interface Callbacks
  {
    void onInstall(@NonNull TransitNetwork network);
    void onUpdate(@NonNull TransitNetwork network);
    void onRemove(@NonNull TransitNetwork network);
    void onOpenLicense(@NonNull TransitNetwork network);
    void onAddCustom();
    void onOpenCatalogue();
  }

  // Ordinals of timetable::InstallStatus.
  private static final int STATUS_INVALID_URL = 2;
  private static final int STATUS_IMPORT_FAILED = 4;
  private static final int STATUS_SAVE_FAILED = 5;

  private static final int TYPE_HEADER = 0;
  private static final int TYPE_NETWORK = 1;
  private static final int TYPE_TEXT = 2;
  private static final int TYPE_BUTTON = 3;

  private static final class Row
  {
    final int type;
    @StringRes
    final int textRes;
    final TransitNetwork network;

    Row(int type, @StringRes int textRes, TransitNetwork network)
    {
      this.type = type;
      this.textRes = textRes;
      this.network = network;
    }
  }

  @NonNull
  private final Callbacks mCallbacks;
  private final List<Row> mRows = new ArrayList<>();

  TransitNetworksAdapter(@NonNull Callbacks callbacks)
  {
    mCallbacks = callbacks;
    setRows(new TransitNetwork[0]);
  }

  void setNetworks(@NonNull TransitNetwork[] networks)
  {
    setRows(networks);
    notifyDataSetChanged();
  }

  private void setRows(@NonNull TransitNetwork[] networks)
  {
    final List<TransitNetwork> installed = new ArrayList<>();
    final List<TransitNetwork> suggested = new ArrayList<>();
    for (TransitNetwork network : networks)
    {
      if (network.validToDays >= 0)
        installed.add(network);
      else if (network.suggested || network.custom || network.state != TransitNetwork.STATE_NOT_INSTALLED)
        suggested.add(network);
    }

    mRows.clear();
    if (!installed.isEmpty())
    {
      mRows.add(new Row(TYPE_HEADER, R.string.transit_networks_installed, null));
      for (TransitNetwork network : installed)
        mRows.add(new Row(TYPE_NETWORK, 0, network));
    }
    if (!suggested.isEmpty())
    {
      mRows.add(new Row(TYPE_HEADER, R.string.transit_networks_suggested, null));
      for (TransitNetwork network : suggested)
        mRows.add(new Row(TYPE_NETWORK, 0, network));
    }
    if (installed.isEmpty() && suggested.isEmpty())
      mRows.add(new Row(TYPE_TEXT, R.string.transit_networks_empty, null));
    mRows.add(new Row(TYPE_BUTTON, R.string.transit_network_add_custom, null));
    mRows.add(new Row(TYPE_BUTTON, R.string.transit_networks_catalogue, null));
  }

  @Override
  public int getItemCount()
  {
    return mRows.size();
  }

  @Override
  public int getItemViewType(int position)
  {
    final Row row = mRows.get(position);
    if (row.type == TYPE_BUTTON && row.textRes == R.string.transit_networks_catalogue)
      return TYPE_BUTTON + 1;
    return row.type;
  }

  @NonNull
  @Override
  public RecyclerView.ViewHolder onCreateViewHolder(@NonNull ViewGroup parent, int viewType)
  {
    final LayoutInflater inflater = LayoutInflater.from(parent.getContext());
    if (viewType == TYPE_NETWORK)
      return new NetworkHolder(inflater.inflate(R.layout.item_transit_network, parent, false));

    final TextView text = (TextView) inflater.inflate(R.layout.item_language, parent, false);
    if (viewType == TYPE_HEADER)
    {
      text.setBackground(null);
      text.setClickable(false);
      TextViewCompat.setTextAppearance(text, R.style.MwmTextAppearance_Body2);
    }
    else if (viewType == TYPE_TEXT)
    {
      text.setBackground(null);
      text.setClickable(false);
      text.setMaxLines(Integer.MAX_VALUE);
      text.getLayoutParams().height = ViewGroup.LayoutParams.WRAP_CONTENT;
    }
    return new TextHolder(text);
  }

  @Override
  public void onBindViewHolder(@NonNull RecyclerView.ViewHolder holder, int position)
  {
    final Row row = mRows.get(position);
    if (holder instanceof NetworkHolder)
    {
      ((NetworkHolder) holder).bind(row.network);
      return;
    }

    final TextView text = ((TextHolder) holder).mText;
    text.setText(row.textRes);
    if (row.type != TYPE_BUTTON)
      return;
    if (row.textRes == R.string.transit_network_add_custom)
      text.setOnClickListener(v -> mCallbacks.onAddCustom());
    else
      text.setOnClickListener(v -> mCallbacks.onOpenCatalogue());
  }

  private static final class TextHolder extends RecyclerView.ViewHolder
  {
    final TextView mText;

    TextHolder(@NonNull View itemView)
    {
      super(itemView);
      mText = (TextView) itemView;
    }
  }

  private final class NetworkHolder extends RecyclerView.ViewHolder
  {
    private final TextView mName;
    private final TextView mStatus;
    private final TextView mLicense;
    private final CircularProgressIndicator mProgress;
    private final TextView mAction;
    private final View mMenu;

    NetworkHolder(@NonNull View itemView)
    {
      super(itemView);
      mName = itemView.findViewById(R.id.name);
      mStatus = itemView.findViewById(R.id.status);
      mLicense = itemView.findViewById(R.id.license);
      mProgress = itemView.findViewById(R.id.progress);
      mAction = itemView.findViewById(R.id.action);
      mMenu = itemView.findViewById(R.id.menu);
    }

    void bind(@NonNull TransitNetwork network)
    {
      final Context context = itemView.getContext();
      final boolean installed = network.validToDays >= 0;
      final boolean busy = network.state == TransitNetwork.STATE_QUEUED || network.state == TransitNetwork.STATE_WORKING;
      final boolean failed = network.state == TransitNetwork.STATE_FAILED;
      final int normalColor = MaterialColors.getColor(itemView, com.google.android.material.R.attr.colorOnSurfaceVariant);
      final int errorColor = MaterialColors.getColor(itemView, com.google.android.material.R.attr.colorError);

      mName.setText(network.name);

      if (busy)
      {
        mStatus.setText(R.string.transit_network_working);
        mStatus.setTextColor(normalColor);
      }
      else if (failed)
      {
        mStatus.setText(errorMessage(network.lastStatus));
        mStatus.setTextColor(errorColor);
      }
      else if (installed)
      {
        final String date = formatDate(context, network.validToDays);
        mStatus.setText(context.getString(network.expired ? R.string.transit_network_expired_since
                                                          : R.string.transit_network_valid_until,
                                          date));
        mStatus.setTextColor(network.expired ? errorColor : normalColor);
      }
      mStatus.setVisibility(busy || failed || installed ? View.VISIBLE : View.GONE);

      mLicense.setText(network.license);
      mLicense.setVisibility(network.license.isEmpty() ? View.GONE : View.VISIBLE);
      final boolean licenseLink = !network.licenseUrl.isEmpty();
      mLicense.setOnClickListener(licenseLink ? v -> mCallbacks.onOpenLicense(network) : null);
      mLicense.setClickable(licenseLink);

      mProgress.setVisibility(busy ? View.VISIBLE : View.GONE);

      final boolean showAction = !busy && (failed || !installed);
      mAction.setVisibility(showAction ? View.VISIBLE : View.GONE);
      if (showAction)
      {
        mAction.setText(failed ? R.string.transit_network_retry : R.string.transit_network_install);
        mAction.setOnClickListener(v -> {
          if (installed)
            mCallbacks.onUpdate(network);
          else
            mCallbacks.onInstall(network);
        });
      }

      final boolean showMenu = !busy && (installed || network.custom);
      mMenu.setVisibility(showMenu ? View.VISIBLE : View.GONE);
      mMenu.setOnClickListener(v -> showMenu(v, network, installed && !failed));
    }

    private void showMenu(@NonNull View anchor, @NonNull TransitNetwork network, boolean canUpdate)
    {
      final PopupMenu menu = new PopupMenu(anchor.getContext(), anchor);
      if (canUpdate)
        menu.getMenu().add(0, R.string.transit_network_update, 0, R.string.transit_network_update);
      menu.getMenu().add(0, R.string.transit_network_remove, 1, R.string.transit_network_remove);
      menu.setOnMenuItemClickListener(item -> {
        if (item.getItemId() == R.string.transit_network_update)
          mCallbacks.onUpdate(network);
        else
          mCallbacks.onRemove(network);
        return true;
      });
      menu.show();
    }
  }

  @StringRes
  private static int errorMessage(int status)
  {
    switch (status)
    {
    case STATUS_INVALID_URL: return R.string.transit_network_error_url;
    case STATUS_IMPORT_FAILED: return R.string.transit_network_error_import;
    case STATUS_SAVE_FAILED: return R.string.transit_network_error_save;
    default: return R.string.transit_network_error_download;
    }
  }

  @NonNull
  private static String formatDate(@NonNull Context context, int days)
  {
    final java.text.DateFormat format = DateFormat.getMediumDateFormat(context);
    format.setTimeZone(TimeZone.getTimeZone("UTC"));
    return format.format(TimeUnit.DAYS.toMillis(days));
  }
}

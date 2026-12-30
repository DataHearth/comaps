package app.organicmaps.settings;

import android.content.Context;
import android.text.format.DateFormat;
import android.view.LayoutInflater;
import android.view.View;
import android.view.ViewGroup;
import android.widget.PopupMenu;
import android.widget.TextView;
import androidx.annotation.NonNull;
import androidx.annotation.Nullable;
import androidx.annotation.StringRes;
import androidx.core.widget.TextViewCompat;
import androidx.recyclerview.widget.RecyclerView;
import app.organicmaps.R;
import app.organicmaps.sdk.downloader.MapManager;
import app.organicmaps.sdk.transit.TransitNetwork;
import app.organicmaps.sdk.util.StringUtils;
import com.google.android.material.color.MaterialColors;
import com.google.android.material.materialswitch.MaterialSwitch;
import com.google.android.material.progressindicator.CircularProgressIndicator;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.TimeZone;
import java.util.TreeMap;
import java.util.concurrent.TimeUnit;
import java.util.function.BiPredicate;
import java.util.function.UnaryOperator;

public class TransitNetworksAdapter extends RecyclerView.Adapter<RecyclerView.ViewHolder>
{
  interface Callbacks
  {
    void onInstall(@NonNull TransitNetwork network);
    void onUpdate(@NonNull TransitNetwork network);
    void onRemove(@NonNull TransitNetwork network);
    void onRename(@NonNull TransitNetwork network);
    void onOpenLicense(@NonNull TransitNetwork network);
    void onAddCustom();
    void onOpenCatalogue();
    void onRealtimeEnabled(boolean enabled);
    void onSaveData(boolean saveData);
    void onEditKey(@NonNull TransitNetwork network);
  }

  // Ordinals of timetable::InstallStatus.
  private static final int STATUS_INVALID_URL = 2;
  private static final int STATUS_IMPORT_FAILED = 4;
  private static final int STATUS_SAVE_FAILED = 5;
  private static final int STATUS_FEED_UNAVAILABLE = 7;

  private static final int TYPE_HEADER = 0;
  private static final int TYPE_NETWORK = 1;
  private static final int TYPE_TEXT = 2;
  private static final int TYPE_BUTTON = 3;
  // TYPE_BUTTON + 1 is the catalogue button.
  private static final int TYPE_SWITCH = 5;

  private static final class Row
  {
    final int type;
    @StringRes
    final int textRes;
    // A map name, for the headers that have no string resource.
    @Nullable
    final String text;
    final TransitNetwork network;

    Row(int type, @StringRes int textRes, @Nullable String text, TransitNetwork network)
    {
      this.type = type;
      this.textRes = textRes;
      this.text = text;
      this.network = network;
    }
  }

  @NonNull
  private final Callbacks mCallbacks;
  private final List<Row> mRows = new ArrayList<>();
  @NonNull
  private TransitNetwork[] mNetworks = new TransitNetwork[0];
  @NonNull
  private String mQuery = "";
  private boolean mRealtimeEnabled = true;
  private boolean mSaveData = true;

  TransitNetworksAdapter(@NonNull Callbacks callbacks)
  {
    mCallbacks = callbacks;
    updateRows();
  }

  void setNetworks(@NonNull TransitNetwork[] networks)
  {
    mNetworks = networks;
    updateRows();
  }

  /// Keeps only the networks that match |query|; a query without words shows the whole screen again.
  void setQuery(@NonNull String query)
  {
    mQuery = query;
    updateRows();
  }

  void setRealtimeSettings(boolean enabled, boolean saveData)
  {
    mRealtimeEnabled = enabled;
    mSaveData = saveData;
    notifyItemRangeChanged(0, 2);
  }

  private void updateRows()
  {
    final boolean searching = !words(mQuery).isEmpty();
    final List<TransitNetwork> installed = new ArrayList<>();
    // By map name, so that the sections come in the order the user reads them.
    final Map<String, List<TransitNetwork>> byMap = new TreeMap<>(String.CASE_INSENSITIVE_ORDER);
    final List<TransitNetwork> severalMaps = new ArrayList<>();
    final List<TransitNetwork> others = new ArrayList<>();
    for (TransitNetwork network : mNetworks)
    {
      if (searching && !matches(network, mQuery, MapManager::nativeGetName, StringUtils::nativeContainsNormalized))
        continue;
      if (network.installed)
        installed.add(network);
      else if (network.localMaps.length == 1)
      {
        final String map = MapManager.nativeGetName(network.localMaps[0]);
        List<TransitNetwork> list = byMap.get(map);
        if (list == null)
        {
          list = new ArrayList<>();
          byMap.put(map, list);
        }
        list.add(network);
      }
      else if (network.localMaps.length > 1)
        severalMaps.add(network);
      else if (network.custom || network.state != TransitNetwork.STATE_NOT_INSTALLED)
        others.add(network);
    }

    mRows.clear();
    if (!searching)
    {
      mRows.add(new Row(TYPE_SWITCH, R.string.transit_realtime, null, null));
      mRows.add(new Row(TYPE_SWITCH, R.string.transit_realtime_save_data, null, null));
    }
    final int switchRows = mRows.size();
    addSection(R.string.transit_networks_installed, null, installed);
    for (Map.Entry<String, List<TransitNetwork>> entry : byMap.entrySet())
      addSection(0, entry.getKey(), entry.getValue());
    addSection(R.string.transit_networks_several_maps, null, severalMaps);
    addSection(R.string.transit_networks_other, null, others);
    if (mRows.size() == switchRows)
      mRows.add(
          new Row(TYPE_TEXT, searching ? R.string.search_not_found : R.string.transit_networks_empty, null, null));
    mRows.add(new Row(TYPE_BUTTON, R.string.transit_network_add_custom, null, null));
    mRows.add(new Row(TYPE_BUTTON, R.string.transit_networks_catalogue, null, null));
    notifyDataSetChanged();
  }

  /// Whether every word of |query| starts a word of what the row of |network| or the names of its maps say.
  static boolean matches(@NonNull TransitNetwork network, @NonNull String query, @NonNull UnaryOperator<String> mapName,
                         @NonNull BiPredicate<String, String> containsNormalized)
  {
    final StringBuilder text = new StringBuilder(network.name).append(' ').append(detail(network));
    for (String map : network.localMaps)
      text.append(' ').append(mapName.apply(map));
    final String textWords = " " + words(text.toString());
    for (String word : words(query).split(" "))
      if (!containsNormalized.test(textWords, " " + word))
        return false;
    return true;
  }

  /// The words of |text| with single spaces between them, so that "haute garonne" finds "Haute-Garonne".
  @NonNull
  private static String words(@NonNull String text)
  {
    return text.replaceAll("[^\\p{L}\\p{M}\\p{N}]+", " ").trim();
  }

  /// Where the networks of the map |countryId| start: their header when they have one, else the first of them.
  int positionOfMap(@NonNull String countryId)
  {
    for (int i = 0; i < mRows.size(); i++)
    {
      final TransitNetwork network = mRows.get(i).network;
      if (network == null || network.installed || !Arrays.asList(network.localMaps).contains(countryId))
        continue;
      final boolean ownHeader = network.localMaps.length == 1 && i > 0 && mRows.get(i - 1).type == TYPE_HEADER;
      return ownHeader ? i - 1 : i;
    }
    return RecyclerView.NO_POSITION;
  }

  private void addSection(@StringRes int titleRes, @Nullable String title, @NonNull List<TransitNetwork> networks)
  {
    if (networks.isEmpty())
      return;
    mRows.add(new Row(TYPE_HEADER, titleRes, title, null));
    for (TransitNetwork network : networks)
      mRows.add(new Row(TYPE_NETWORK, 0, null, network));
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
    if (viewType == TYPE_SWITCH)
      return new SwitchHolder(inflater.inflate(R.layout.item_transit_switch, parent, false));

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
    if (holder instanceof SwitchHolder)
    {
      if (row.textRes == R.string.transit_realtime)
        ((SwitchHolder) holder)
            .bind(R.string.transit_realtime, R.string.transit_realtime_summary, mRealtimeEnabled, true,
                  mCallbacks::onRealtimeEnabled);
      else
        ((SwitchHolder) holder)
            .bind(R.string.transit_realtime_save_data, R.string.transit_realtime_save_data_summary, mSaveData,
                  mRealtimeEnabled, mCallbacks::onSaveData);
      return;
    }

    final TextView text = ((TextHolder) holder).mText;
    if (row.text != null)
      text.setText(row.text);
    else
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

  private interface OnToggle
  {
    void onToggle(boolean checked);
  }

  private static final class SwitchHolder extends RecyclerView.ViewHolder
  {
    // Material's opacity for disabled content.
    private static final float DISABLED_ALPHA = 0.38f;

    private final TextView mTitle;
    private final TextView mSummary;
    private final MaterialSwitch mToggle;

    SwitchHolder(@NonNull View itemView)
    {
      super(itemView);
      mTitle = itemView.findViewById(R.id.title);
      mSummary = itemView.findViewById(R.id.summary);
      mToggle = itemView.findViewById(R.id.toggle);
    }

    void bind(@StringRes int title, @StringRes int summary, boolean checked, boolean enabled,
              @NonNull OnToggle onToggle)
    {
      mTitle.setText(title);
      mSummary.setText(summary);
      mToggle.setChecked(checked);
      itemView.setEnabled(enabled);
      final float textAlpha = enabled ? 1f : DISABLED_ALPHA;
      mTitle.setAlpha(textAlpha);
      mSummary.setAlpha(textAlpha);
      mToggle.setEnabled(enabled);
      itemView.setOnClickListener(enabled ? v -> {
        mToggle.toggle();
        onToggle.onToggle(mToggle.isChecked());
      } : null);
      itemView.setClickable(enabled);
    }
  }

  private final class NetworkHolder extends RecyclerView.ViewHolder
  {
    private final TextView mName;
    private final TextView mDetail;
    private final TextView mStatus;
    private final TextView mRealtime;
    private final TextView mLicense;
    private final CircularProgressIndicator mProgress;
    private final TextView mAction;
    private final View mMenu;

    NetworkHolder(@NonNull View itemView)
    {
      super(itemView);
      mName = itemView.findViewById(R.id.name);
      mDetail = itemView.findViewById(R.id.detail);
      mStatus = itemView.findViewById(R.id.status);
      mRealtime = itemView.findViewById(R.id.realtime);
      mLicense = itemView.findViewById(R.id.license);
      mProgress = itemView.findViewById(R.id.progress);
      mAction = itemView.findViewById(R.id.action);
      mMenu = itemView.findViewById(R.id.menu);
    }

    void bind(@NonNull TransitNetwork network)
    {
      final Context context = itemView.getContext();
      final boolean installed = network.installed;
      final boolean busy =
          network.state == TransitNetwork.STATE_QUEUED || network.state == TransitNetwork.STATE_WORKING;
      final boolean failed = network.state == TransitNetwork.STATE_FAILED;
      final int normalColor =
          MaterialColors.getColor(itemView, com.google.android.material.R.attr.colorOnSurfaceVariant);
      final int errorColor = MaterialColors.getColor(itemView, com.google.android.material.R.attr.colorError);

      mName.setText(network.name);
      final String detail = detail(network);
      mDetail.setText(detail);
      mDetail.setVisibility(detail.equalsIgnoreCase(network.name) ? View.GONE : View.VISIBLE);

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
        mStatus.setText(context.getString(
            network.expired ? R.string.transit_network_expired_since : R.string.transit_network_valid_until, date));
        mStatus.setTextColor(network.expired ? errorColor : normalColor);
      }
      mStatus.setVisibility(busy || failed || installed ? View.VISIBLE : View.GONE);

      final int realtime = installed ? realtimeStatus(network.realtimeKeyState) : 0;
      mRealtime.setVisibility(realtime == 0 ? View.GONE : View.VISIBLE);
      if (realtime != 0)
      {
        mRealtime.setText(realtime);
        mRealtime.setTextColor(realtime == R.string.transit_realtime_key_refused ? errorColor : normalColor);
        mRealtime.setOnClickListener(v -> mCallbacks.onEditKey(network));
      }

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
      mMenu.setOnClickListener(v -> showMenu(v, network, installed, installed && !failed));
    }

    private void showMenu(@NonNull View anchor, @NonNull TransitNetwork network, boolean canRename, boolean canUpdate)
    {
      final PopupMenu menu = new PopupMenu(anchor.getContext(), anchor);
      if (canUpdate)
        menu.getMenu().add(0, R.string.transit_network_update, 0, R.string.transit_network_update);
      if (canRename)
        menu.getMenu().add(0, R.string.transit_network_rename, 1, R.string.transit_network_rename);
      menu.getMenu().add(0, R.string.transit_network_remove, 2, R.string.transit_network_remove);
      menu.setOnMenuItemClickListener(item -> {
        if (item.getItemId() == R.string.transit_network_update)
          mCallbacks.onUpdate(network);
        else if (item.getItemId() == R.string.transit_network_rename)
          mCallbacks.onRename(network);
        else
          mCallbacks.onRemove(network);
        return true;
      });
      menu.show();
    }
  }

  /// The real-time line of a network from the states of its keys, worst first; 0 when it has no closed feed.
  @StringRes
  static int realtimeStatus(@NonNull int[] keyStates)
  {
    if (keyStates.length == 0)
      return 0;
    boolean required = false;
    for (int state : keyStates)
    {
      if (state == TransitNetwork.KEY_REFUSED)
        return R.string.transit_realtime_key_refused;
      if (state == TransitNetwork.KEY_REQUIRED)
        required = true;
    }
    return required ? R.string.transit_realtime_key_required : R.string.transit_realtime_key_saved;
  }

  @StringRes
  public static int errorMessage(int status)
  {
    switch (status)
    {
    case STATUS_INVALID_URL: return R.string.transit_network_error_url;
    case STATUS_IMPORT_FAILED: return R.string.transit_network_error_import;
    case STATUS_SAVE_FAILED: return R.string.transit_network_error_save;
    case STATUS_FEED_UNAVAILABLE: return R.string.transit_network_error_unavailable;
    default: return R.string.transit_network_error_download;
    }
  }

  // The catalogue id is the title of the published dataset: it says where the network runs when the name
  // is only an operator, and tells apart several feeds of one operator.
  @NonNull
  private static String detail(@NonNull TransitNetwork network)
  {
    return network.custom ? network.url : datasetTitle(network.id);
  }

  /// The catalogue id as a sentence, without the resource number some ids end with.
  @NonNull
  private static String datasetTitle(@NonNull String id)
  {
    final String title = id.replaceAll("(-+\\d{5,})+$", "").replace('-', ' ').trim();
    return title.isEmpty() ? id : title.substring(0, 1).toUpperCase(Locale.ROOT) + title.substring(1);
  }

  @NonNull
  private static String formatDate(@NonNull Context context, int days)
  {
    final java.text.DateFormat format = DateFormat.getMediumDateFormat(context);
    format.setTimeZone(TimeZone.getTimeZone("UTC"));
    return format.format(TimeUnit.DAYS.toMillis(days));
  }
}

package app.organicmaps.widget.placepage.sections;

import android.content.Intent;
import android.graphics.Color;
import android.graphics.drawable.GradientDrawable;
import android.os.Bundle;
import android.text.format.DateFormat;
import android.view.LayoutInflater;
import android.view.View;
import android.view.ViewGroup;
import android.widget.LinearLayout;
import androidx.annotation.ColorInt;
import androidx.annotation.NonNull;
import androidx.annotation.Nullable;
import androidx.annotation.StringRes;
import androidx.core.graphics.ColorUtils;
import androidx.fragment.app.Fragment;
import androidx.lifecycle.Observer;
import androidx.lifecycle.ViewModelProvider;
import app.organicmaps.R;
import app.organicmaps.sdk.bookmarks.data.MapObject;
import app.organicmaps.sdk.downloader.MapManager;
import app.organicmaps.sdk.transit.StopBoard;
import app.organicmaps.sdk.transit.TransitDepartures;
import app.organicmaps.sdk.transit.TransitNetwork;
import app.organicmaps.sdk.transit.TransitNetworks;
import app.organicmaps.sdk.util.concurrency.UiThread;
import app.organicmaps.settings.SettingsActivity;
import app.organicmaps.settings.TransitNetworksAdapter;
import app.organicmaps.util.UiUtils;
import app.organicmaps.widget.placepage.PlacePageViewModel;
import com.google.android.material.button.MaterialButton;
import com.google.android.material.textview.MaterialTextView;
import java.util.Objects;
import java.util.TimeZone;
import java.util.concurrent.TimeUnit;

public class PlacePageTransitFragment extends Fragment implements Observer<MapObject>, TransitNetworks.Listener
{
  private static final long REFRESH_INTERVAL_MS = TimeUnit.SECONDS.toMillis(30);
  private static final float ROUTE_CORNER_RADIUS_DP = 4;

  static final int UPDATE_IDLE = 0;
  static final int UPDATE_WORKING = 1;
  static final int UPDATE_FAILED = 2;

  private final Runnable mRefreshTask = this::refresh;
  private PlacePageViewModel mViewModel;
  private LinearLayout mMessages;
  private LinearLayout mRows;

  /// Every stop or station gets the section, even with nothing to show yet: the installed timetables load in the
  /// background after start, and only the section listens for the networks to change.
  public static boolean hasSection(@Nullable StopBoard board)
  {
    return board != null;
  }

  /// The section shows for a stop that an installed network serves, or for which the directory lists one to install.
  public static boolean hasContent(@Nullable StopBoard board)
  {
    return board != null && (board.status != StopBoard.STATUS_NO_NETWORK || board.suggestInstall);
  }

  static int updateState(@NonNull TransitNetwork[] networks, @NonNull String id)
  {
    final TransitNetwork network = findNetwork(networks, id);
    if (network == null)
      return UPDATE_IDLE;
    if (network.state == TransitNetwork.STATE_QUEUED || network.state == TransitNetwork.STATE_WORKING)
      return UPDATE_WORKING;
    return network.state == TransitNetwork.STATE_FAILED ? UPDATE_FAILED : UPDATE_IDLE;
  }

  @Nullable
  private static TransitNetwork findNetwork(@NonNull TransitNetwork[] networks, @NonNull String id)
  {
    for (TransitNetwork network : networks)
    {
      if (network.id.equals(id))
        return network;
    }
    return null;
  }

  @Nullable
  @Override
  public View onCreateView(@NonNull LayoutInflater inflater, @Nullable ViewGroup container,
                           @Nullable Bundle savedInstanceState)
  {
    mViewModel = new ViewModelProvider(requireActivity()).get(PlacePageViewModel.class);
    return inflater.inflate(R.layout.place_page_transit_fragment, container, false);
  }

  @Override
  public void onViewCreated(@NonNull View view, @Nullable Bundle savedInstanceState)
  {
    super.onViewCreated(view, savedInstanceState);
    mMessages = view.findViewById(R.id.transit_messages);
    mRows = view.findViewById(R.id.transit_rows);
    UiUtils.hide(view);
  }

  @Override
  public void onStart()
  {
    super.onStart();
    TransitNetworks.addListener(this);
    mViewModel.getMapObject().observe(requireActivity(), this);
  }

  @Override
  public void onStop()
  {
    super.onStop();
    mViewModel.getMapObject().removeObserver(this);
    TransitNetworks.removeListener(this);
    UiThread.cancelDelayedTasks(mRefreshTask);
  }

  @Override
  public void onChanged(@Nullable MapObject mapObject)
  {
    if (mapObject != null)
      refresh();
  }

  @Override
  public void onNetworksChanged()
  {
    refresh();
  }

  private void refresh()
  {
    UiThread.cancelDelayedTasks(mRefreshTask);

    // Read before the board: the board has no departure before the native clock, so formatting drops none.
    final long nowUtcSec = TimeUnit.MILLISECONDS.toSeconds(System.currentTimeMillis());
    final StopBoard board = TransitDepartures.nativeGetForSelection();
    mMessages.removeAllViews();
    mRows.removeAllViews();
    if (!hasContent(board))
    {
      UiUtils.hide(requireView());
      return;
    }
    UiUtils.show(requireView());
    // A hidden section waits for onNetworksChanged instead: the board of a stop that no network serves only changes
    // with the networks.
    UiThread.runLater(mRefreshTask, REFRESH_INTERVAL_MS);

    if (board.status == StopBoard.STATUS_NO_MORE_TODAY)
      addMessage(getString(R.string.transit_departures_no_more_today), 0, null);
    else if (board.status == StopBoard.STATUS_NO_SERVICE)
      addMessage(getString(R.string.transit_departures_no_service), 0, null);
    else if (board.status == StopBoard.STATUS_NO_NETWORK)
    {
      final String map = MapManager.nativeGetSelectedCountry();
      addMessage(getString(R.string.transit_networks_available), R.string.transit_networks_view,
                 v -> openTransitNetworks(map));
    }
    final TransitNetwork[] networks =
        board.expired.length == 0 ? new TransitNetwork[0] : TransitNetworks.nativeGetNetworks();
    for (StopBoard.Expired expired : board.expired)
      addExpiredMessage(expired, networks);

    final LayoutInflater inflater = LayoutInflater.from(requireContext());
    final java.text.DateFormat clock = DateFormat.getTimeFormat(requireContext());
    final String minutesUnit = getString(R.string.minute);
    final String tomorrow = getString(R.string.transit_departures_tomorrow);
    for (StopBoard.Row row : board.rows)
    {
      final View item = inflater.inflate(R.layout.item_transit_departure_row, mRows, false);
      final MaterialTextView route = item.findViewById(R.id.transit_route);
      route.setText(row.shortName().isEmpty() ? row.longName() : row.shortName());
      route.setTextColor(routeTextColor(row.color(), row.textColor()));
      route.setBackground(routeBackground(row.color()));
      final MaterialTextView headsign = item.findViewById(R.id.transit_headsign);
      headsign.setText(row.headsign());
      final MaterialTextView times = item.findViewById(R.id.transit_times);
      times.setText(DepartureTimesFormatter.format(row.departuresUtcSec(), nowUtcSec, row.nextDay(), minutesUnit,
                                                   tomorrow, clock));
      mRows.addView(item);
    }
  }

  private void addExpiredMessage(@NonNull StopBoard.Expired expired, @NonNull TransitNetwork[] networks)
  {
    final String text =
        getString(R.string.transit_departures_expired, expired.networkName(), formatDate(expired.validToDays()));
    final View.OnClickListener update = v -> TransitNetworks.nativeUpdate(expired.networkId());
    switch (updateState(networks, expired.networkId()))
    {
    case UPDATE_WORKING -> addMessage(text + "\n" + getString(R.string.transit_network_working), 0, null);
    case UPDATE_FAILED ->
    {
      final int status = Objects.requireNonNull(findNetwork(networks, expired.networkId())).lastStatus;
      addMessage(text + "\n" + getString(TransitNetworksAdapter.errorMessage(status)), R.string.transit_network_retry,
                 update);
    }
    default -> addMessage(text, R.string.transit_network_update, update);
    }
  }

  private void addMessage(@NonNull String text, @StringRes int action, @Nullable View.OnClickListener onAction)
  {
    final View item = LayoutInflater.from(requireContext()).inflate(R.layout.item_transit_message, mMessages, false);
    final MaterialTextView message = item.findViewById(R.id.transit_message_text);
    message.setText(text);
    if (onAction != null)
    {
      final MaterialButton button = item.findViewById(R.id.transit_message_action);
      button.setText(action);
      button.setOnClickListener(onAction);
      UiUtils.show(button);
    }
    mMessages.addView(item);
  }

  private void openTransitNetworks(@Nullable String map)
  {
    final Intent intent = new Intent(requireActivity(), SettingsActivity.class);
    intent.putExtra(SettingsActivity.EXTRA_OPEN_TRANSIT_NETWORKS, true);
    intent.putExtra(SettingsActivity.EXTRA_TRANSIT_MAP, map);
    startActivity(intent);
  }

  @NonNull
  private String formatDate(int days)
  {
    final java.text.DateFormat format = DateFormat.getMediumDateFormat(requireContext());
    format.setTimeZone(TimeZone.getTimeZone("UTC"));
    return format.format(TimeUnit.DAYS.toMillis(days));
  }

  @NonNull
  private GradientDrawable routeBackground(@ColorInt int color)
  {
    final GradientDrawable background = new GradientDrawable();
    background.setColor(color);
    background.setCornerRadius(ROUTE_CORNER_RADIUS_DP * getResources().getDisplayMetrics().density);
    return background;
  }

  @ColorInt
  private static int routeTextColor(@ColorInt int color, @ColorInt int textColor)
  {
    if (color != textColor)
      return textColor;
    return ColorUtils.calculateContrast(Color.WHITE, color) >= ColorUtils.calculateContrast(Color.BLACK, color)
      ? Color.WHITE
      : Color.BLACK;
  }
}

package app.organicmaps.widget.placepage.sections;

import android.animation.ObjectAnimator;
import android.animation.ValueAnimator;
import android.content.Intent;
import android.graphics.Color;
import android.graphics.drawable.GradientDrawable;
import android.os.Bundle;
import android.os.SystemClock;
import android.text.SpannableStringBuilder;
import android.text.TextUtils;
import android.text.Spanned;
import android.text.format.DateFormat;
import android.text.style.ForegroundColorSpan;
import android.text.style.StrikethroughSpan;
import android.view.LayoutInflater;
import android.view.View;
import android.view.ViewGroup;
import android.view.animation.LinearInterpolator;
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
import app.organicmaps.util.ThemeUtils;
import app.organicmaps.util.UiUtils;
import app.organicmaps.widget.placepage.PlacePageViewModel;
import com.google.android.material.button.MaterialButton;
import com.google.android.material.textview.MaterialTextView;
import java.util.ArrayList;
import java.util.HashSet;
import java.util.List;
import java.util.Objects;
import java.util.Set;
import java.util.TimeZone;
import java.util.concurrent.TimeUnit;

public class PlacePageTransitFragment extends Fragment implements Observer<MapObject>, TransitNetworks.Listener
{
  private static final long REFRESH_INTERVAL_MS = TimeUnit.SECONDS.toMillis(30);
  // While a requested refresh runs, the board is read often so that the estimates show as soon as they land.
  private static final long REFRESHING_INTERVAL_MS = TimeUnit.SECONDS.toMillis(1);
  private static final long REFRESHING_TIMEOUT_MS = TimeUnit.SECONDS.toMillis(15);
  private static final long SPIN_DURATION_MS = 900;
  private static final int SPIN_LEVELS = 10000;
  private static final float ROUTE_CORNER_RADIUS_DP = 4;
  private static final float ROUTE_COLUMN_MAX_DP = 96;
  private static final int ALERTS_FOLDED = 3;
  private static final String REALTIME_MARK = "\u25CF ";

  static final int UPDATE_IDLE = 0;
  static final int UPDATE_WORKING = 1;
  static final int UPDATE_FAILED = 2;

  private final Runnable mRefreshTask = this::refresh;
  private PlacePageViewModel mViewModel;
  private LinearLayout mAlerts;
  private LinearLayout mMessages;
  private LinearLayout mRows;
  private LinearLayout mRealtime;
  private View mAlertsDivider;
  // A refresh the user asked for runs until the board's estimates are newer than these, or the timeout.
  private long mRefreshRequestedMs;
  private long mRefreshFromUtc;
  @Nullable
  private ObjectAnimator mSpin;
  // Survive the periodic rebuild of the section; forgotten when the selection changes.
  private final Set<String> mOpenAlerts = new HashSet<>();
  private boolean mAllAlertsShown;

  /// Every stop or station gets the section, even with nothing to show yet: the installed timetables load in the
  /// background after start, and only the section listens for the networks to change.
  public static boolean hasSection(@Nullable StopBoard board)
  {
    return board != null;
  }

  /// The section shows for a stop that an installed network serves, that has a disruption, or for which the directory
  /// lists a network to install.
  public static boolean hasContent(@Nullable StopBoard board)
  {
    if (board == null)
      return false;
    return board.status != StopBoard.STATUS_NO_NETWORK || board.suggestInstall || board.alerts.length > 0;
  }

  static int shownAlerts(int total, boolean expanded)
  {
    return expanded ? total : Math.min(total, ALERTS_FOLDED);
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
    mAlerts = view.findViewById(R.id.transit_alerts);
    mMessages = view.findViewById(R.id.transit_messages);
    mRows = view.findViewById(R.id.transit_rows);
    mRealtime = view.findViewById(R.id.transit_realtime);
    mAlertsDivider = view.findViewById(R.id.transit_alerts_divider);
    UiUtils.hide(view);
  }

  @Override
  public void onStart()
  {
    super.onStart();
    TransitNetworks.addListener(this);
    TransitDepartures.nativeWatchSelection(true);
    mViewModel.getMapObject().observe(requireActivity(), this);
  }

  @Override
  public void onStop()
  {
    super.onStop();
    mViewModel.getMapObject().removeObserver(this);
    TransitNetworks.removeListener(this);
    TransitDepartures.nativeWatchSelection(false);
    UiThread.cancelDelayedTasks(mRefreshTask);
    stopSpin();
  }

  @Override
  public void onChanged(@Nullable MapObject mapObject)
  {
    mOpenAlerts.clear();
    mAllAlertsShown = false;
    mRefreshRequestedMs = 0;
    TransitDepartures.nativeWatchSelection(true);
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
    mAlerts.removeAllViews();
    mMessages.removeAllViews();
    mRows.removeAllViews();
    mRealtime.removeAllViews();
    stopSpin();
    if (!hasContent(board))
    {
      UiUtils.hide(requireView());
      return;
    }
    UiUtils.show(requireView());
    final boolean refreshing = isRefreshing(board.realtimeAtUtc);
    // A hidden section waits for onNetworksChanged instead: the board of a stop that no network serves only changes
    // with the networks.
    UiThread.runLater(mRefreshTask, refreshing ? REFRESHING_INTERVAL_MS : REFRESH_INTERVAL_MS);

    if (board.status == StopBoard.STATUS_NO_MORE_TODAY)
      addMessage(getString(R.string.transit_departures_no_more_today), 0, null);
    else if (board.status == StopBoard.STATUS_NO_SERVICE)
      addMessage(getString(R.string.transit_departures_no_service), 0, null);
    else if (board.status == StopBoard.STATUS_NO_NETWORK && board.suggestInstall)
    {
      final String map = MapManager.nativeGetSelectedCountry();
      addMessage(getString(R.string.transit_networks_available), R.string.transit_networks_view,
                 v -> openTransitNetworks(map));
    }
    addAlerts(board.alerts);
    UiUtils.showIf(board.alerts.length > 0 && board.rows.length > 0, mAlertsDivider);
    final TransitNetwork[] networks =
        board.expired.length == 0 ? new TransitNetwork[0] : TransitNetworks.nativeGetNetworks();
    for (StopBoard.Expired expired : board.expired)
      addExpiredMessage(expired, networks);

    final LayoutInflater inflater = LayoutInflater.from(requireContext());
    final java.text.DateFormat clock = DateFormat.getTimeFormat(requireContext());
    final String minutesUnit = getString(R.string.minute);
    // The "no more today" message already says that every row is tomorrow's.
    final String tomorrow =
        board.status == StopBoard.STATUS_NO_MORE_TODAY ? "" : getString(R.string.transit_departures_tomorrow);
    final int realtimeColor = ThemeUtils.getColor(requireContext(), androidx.appcompat.R.attr.colorPrimary);
    final List<MaterialTextView> routes = new ArrayList<>(board.rows.length);
    for (StopBoard.Row row : board.rows)
    {
      final View item = inflater.inflate(R.layout.item_transit_departure_row, mRows, false);
      final MaterialTextView route = item.findViewById(R.id.transit_route);
      route.setText(row.shortName().isEmpty() ? row.longName() : row.shortName());
      route.setTextColor(routeTextColor(row.color(), row.textColor()));
      route.setBackground(routeBackground(row.color()));
      routes.add(route);
      final MaterialTextView headsign = item.findViewById(R.id.transit_headsign);
      headsign.setText(row.headsign());
      final List<DepartureTimesFormatter.Piece> pieces =
          DepartureTimesFormatter.pieces(row.departures(), nowUtcSec, row.nextDay(), minutesUnit, tomorrow, clock);
      final MaterialTextView next = item.findViewById(R.id.transit_time_next);
      final MaterialTextView later = item.findViewById(R.id.transit_time_later);
      next.setText(pieces.isEmpty() ? "" : departuresText(pieces.subList(0, 1), realtimeColor));
      if (pieces.size() > 1)
      {
        later.setText(TextUtils.expandTemplate(getText(R.string.transit_departures_later),
                                               departuresText(pieces.subList(1, pieces.size()), realtimeColor)));
        UiUtils.show(later);
      }
      mRows.addView(item);
    }
    alignRouteColumn(routes);

    if (board.manualRefresh)
    {
      final View item = inflater.inflate(R.layout.item_transit_realtime, mRealtime, false);
      final MaterialTextView at = item.findViewById(R.id.transit_realtime_text);
      at.setText(board.realtimeAtUtc == 0
                     ? getString(R.string.transit_realtime_never)
                     : getString(R.string.transit_realtime_at,
                                 clock.format(TimeUnit.SECONDS.toMillis(board.realtimeAtUtc))));
      final MaterialButton button = item.findViewById(R.id.transit_realtime_refresh);
      if (refreshing)
        startSpin(button);
      button.setOnClickListener(v -> {
        if (isRefreshing(board.realtimeAtUtc))
          return;
        mRefreshRequestedMs = SystemClock.elapsedRealtime();
        mRefreshFromUtc = board.realtimeAtUtc;
        TransitDepartures.nativeRefreshRealtime();
        refresh();
      });
      mRealtime.addView(item);
    }
  }

  private boolean isRefreshing(long realtimeAtUtc)
  {
    if (mRefreshRequestedMs == 0)
      return false;
    if (realtimeAtUtc > mRefreshFromUtc || SystemClock.elapsedRealtime() - mRefreshRequestedMs > REFRESHING_TIMEOUT_MS)
    {
      mRefreshRequestedMs = 0;
      return false;
    }
    return true;
  }

  private void startSpin(@NonNull MaterialButton button)
  {
    final android.graphics.drawable.Drawable icon = button.getIcon();
    if (icon == null)
      return;
    mSpin = ObjectAnimator.ofInt(icon, "level", 0, SPIN_LEVELS);
    mSpin.setDuration(SPIN_DURATION_MS);
    mSpin.setRepeatCount(ValueAnimator.INFINITE);
    mSpin.setInterpolator(new LinearInterpolator());
    mSpin.start();
    // The section is rebuilt every second while refreshing: carry on the turn instead of restarting it.
    mSpin.setCurrentPlayTime((SystemClock.elapsedRealtime() - mRefreshRequestedMs) % SPIN_DURATION_MS);
  }

  private void stopSpin()
  {
    if (mSpin != null)
      mSpin.cancel();
    mSpin = null;
  }

  // One width for every route badge, so that headsigns start in one column; a long name is cut rather than
  // squeezing the headsigns.
  private void alignRouteColumn(@NonNull List<MaterialTextView> routes)
  {
    final int maxWidth = Math.round(ROUTE_COLUMN_MAX_DP * getResources().getDisplayMetrics().density);
    int width = 0;
    for (MaterialTextView route : routes)
    {
      route.measure(View.MeasureSpec.UNSPECIFIED, View.MeasureSpec.UNSPECIFIED);
      width = Math.max(width, Math.min(route.getMeasuredWidth(), maxWidth));
    }
    for (MaterialTextView route : routes)
      route.setWidth(width);
  }

  @NonNull
  private static CharSequence departuresText(@NonNull List<DepartureTimesFormatter.Piece> pieces,
                                             @ColorInt int realtimeColor)
  {
    final SpannableStringBuilder text = new SpannableStringBuilder();
    for (DepartureTimesFormatter.Piece piece : pieces)
    {
      if (piece.realtime())
      {
        text.append(REALTIME_MARK, new ForegroundColorSpan(realtimeColor), Spanned.SPAN_EXCLUSIVE_EXCLUSIVE);
        break;
      }
    }
    final int timesStart = text.length();
    for (DepartureTimesFormatter.Piece piece : pieces)
    {
      if (text.length() > timesStart)
        text.append(", ");
      final int start = text.length();
      text.append(piece.text());
      if (piece.realtime())
        text.setSpan(new ForegroundColorSpan(realtimeColor), start, text.length(), Spanned.SPAN_EXCLUSIVE_EXCLUSIVE);
      if (piece.cancelled())
        text.setSpan(new StrikethroughSpan(), start, text.length(), Spanned.SPAN_EXCLUSIVE_EXCLUSIVE);
    }
    return text;
  }

  private void addAlerts(@NonNull StopBoard.Alert[] alerts)
  {
    final LayoutInflater inflater = LayoutInflater.from(requireContext());
    final int shown = shownAlerts(alerts.length, mAllAlertsShown);
    for (int i = 0; i < shown; ++i)
    {
      final StopBoard.Alert alert = alerts[i];
      final String key = alert.networkId() + '\n' + alert.title() + '\n' + alert.text();
      final View item = inflater.inflate(R.layout.item_transit_alert, mAlerts, false);
      final MaterialTextView title = item.findViewById(R.id.transit_alert_title);
      final MaterialTextView text = item.findViewById(R.id.transit_alert_text);
      title.setText(alert.title());
      text.setText(alert.text());
      showAlert(title, text, mOpenAlerts.contains(key));
      item.setOnClickListener(v -> {
        final boolean open = !mOpenAlerts.remove(key);
        if (open)
          mOpenAlerts.add(key);
        showAlert(title, text, open);
      });
      mAlerts.addView(item);
    }
    final int hidden = alerts.length - shown;
    if (hidden > 0)
    {
      final MaterialButton more =
          (MaterialButton) inflater.inflate(R.layout.item_transit_alerts_more, mAlerts, false);
      more.setText(getResources().getQuantityString(R.plurals.transit_alerts_more, hidden, hidden));
      more.setOnClickListener(v -> {
        mAllAlertsShown = true;
        refresh();
      });
      mAlerts.addView(more);
    }
  }

  private static void showAlert(@NonNull MaterialTextView title, @NonNull MaterialTextView text, boolean open)
  {
    title.setMaxLines(open ? Integer.MAX_VALUE : 1);
    UiUtils.showIf(open && text.length() > 0, text);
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
    addMessage(mMessages, text, action == 0 ? "" : getString(action), onAction);
  }

  private void addMessage(@NonNull LinearLayout container, @NonNull String text, @NonNull String action,
                          @Nullable View.OnClickListener onAction)
  {
    final View item = LayoutInflater.from(requireContext()).inflate(R.layout.item_transit_message, container, false);
    final MaterialTextView message = item.findViewById(R.id.transit_message_text);
    message.setText(text);
    if (onAction != null)
    {
      final MaterialButton button = item.findViewById(R.id.transit_message_action);
      button.setText(action);
      button.setOnClickListener(onAction);
      UiUtils.show(button);
    }
    container.addView(item);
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

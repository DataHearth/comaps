package app.organicmaps.widget.placepage.sections;

import android.os.Bundle;
import android.text.SpannableStringBuilder;
import android.text.Spanned;
import android.text.TextUtils;
import android.text.format.DateFormat;
import android.text.style.ForegroundColorSpan;
import android.text.style.StrikethroughSpan;
import android.view.LayoutInflater;
import android.view.View;
import android.view.ViewGroup;
import android.widget.LinearLayout;
import androidx.annotation.ColorInt;
import androidx.annotation.NonNull;
import androidx.annotation.Nullable;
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
import app.organicmaps.util.UiUtils;
import app.organicmaps.widget.TransitAlertsView;
import app.organicmaps.widget.TransitMessages;
import app.organicmaps.widget.TransitRealtimeView;
import app.organicmaps.widget.TransitStyle;
import app.organicmaps.widget.placepage.PlacePageViewModel;
import com.google.android.material.textview.MaterialTextView;
import java.util.ArrayList;
import java.util.List;
import java.util.concurrent.TimeUnit;

public class PlacePageTransitFragment extends Fragment implements Observer<MapObject>, TransitNetworks.Listener
{
  private static final long REFRESH_INTERVAL_MS = TimeUnit.SECONDS.toMillis(30);
  // While a requested refresh runs, the board is read often so that the estimates show as soon as they land.
  private static final long REFRESHING_INTERVAL_MS = TimeUnit.SECONDS.toMillis(1);

  private final Runnable mRefreshTask = this::refresh;
  private PlacePageViewModel mViewModel;
  private TransitAlertsView mAlerts;
  private LinearLayout mMessages;
  private LinearLayout mRows;
  private TransitRealtimeView mRealtime;
  private View mAlertsDivider;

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
    mRealtime.setOnRequest(this::refresh);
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
  }

  @Override
  public void onChanged(@Nullable MapObject mapObject)
  {
    mAlerts.reset();
    mRealtime.reset();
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
    mMessages.removeAllViews();
    mRows.removeAllViews();
    if (!hasContent(board))
    {
      UiUtils.hide(requireView());
      return;
    }
    UiUtils.show(requireView());
    mRealtime.show(board.manualRefresh, board.realtimeAtUtc);
    // A hidden section waits for onNetworksChanged instead: the board of a stop that no network serves only changes
    // with the networks.
    UiThread.runLater(mRefreshTask, mRealtime.isRefreshing() ? REFRESHING_INTERVAL_MS : REFRESH_INTERVAL_MS);

    if (board.status == StopBoard.STATUS_NO_MORE_TODAY)
      TransitMessages.show(addMessage(), getString(R.string.transit_departures_no_more_today));
    else if (board.status == StopBoard.STATUS_NO_SERVICE)
      TransitMessages.show(addMessage(), getString(R.string.transit_departures_no_service));
    else if (board.status == StopBoard.STATUS_NO_NETWORK && board.suggestInstall)
    {
      final String map = MapManager.nativeGetSelectedCountry();
      TransitMessages.show(addMessage(), getString(R.string.transit_networks_available), R.string.transit_networks_view,
                           v -> SettingsActivity.openTransitNetworks(requireActivity(), map));
    }
    mAlerts.show(List.of(board.alerts));
    UiUtils.showIf(board.alerts.length > 0 && board.rows.length > 0, mAlertsDivider);
    final TransitNetwork[] networks =
        board.expired.length == 0 ? new TransitNetwork[0] : TransitNetworks.nativeGetNetworks();
    for (StopBoard.Expired expired : board.expired)
      TransitMessages.showExpired(addMessage(), expired, networks);

    final LayoutInflater inflater = LayoutInflater.from(requireContext());
    final java.text.DateFormat clock = DateFormat.getTimeFormat(requireContext());
    final String minutesUnit = getString(R.string.minute);
    // The "no more today" message already says that every row is tomorrow's.
    final String tomorrow =
        board.status == StopBoard.STATUS_NO_MORE_TODAY ? "" : getString(R.string.transit_departures_tomorrow);
    final int realtimeColor = TransitStyle.realtimeColor(requireContext());
    final List<MaterialTextView> routes = new ArrayList<>(board.rows.length);
    for (StopBoard.Row row : board.rows)
    {
      final View item = inflater.inflate(R.layout.item_transit_departure_row, mRows, false);
      final MaterialTextView route = item.findViewById(R.id.transit_route);
      TransitStyle.showRoute(route, row.shortName().isEmpty() ? row.longName() : row.shortName(), row.color(),
                             row.textColor());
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
  }

  // One width for every route badge, so that headsigns start in one column; a long name is cut rather than
  // squeezing the headsigns.
  private void alignRouteColumn(@NonNull List<MaterialTextView> routes)
  {
    final int maxWidth = TransitStyle.maxRouteWidth(getResources());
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
        text.append(TransitStyle.REALTIME_MARK + " ", new ForegroundColorSpan(realtimeColor),
                    Spanned.SPAN_EXCLUSIVE_EXCLUSIVE);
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

  @NonNull
  private View addMessage()
  {
    final View item = LayoutInflater.from(requireContext()).inflate(R.layout.item_transit_message, mMessages, false);
    mMessages.addView(item);
    return item;
  }
}

package app.organicmaps.routing;

import android.content.Context;
import android.content.res.Resources;
import android.text.Spannable;
import android.text.SpannableStringBuilder;
import android.text.TextUtils;
import android.text.format.DateFormat;
import android.text.style.ForegroundColorSpan;
import android.view.LayoutInflater;
import android.view.View;
import android.view.ViewGroup;
import android.view.ViewTreeObserver;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;
import androidx.annotation.NonNull;
import androidx.constraintlayout.widget.ConstraintLayout;
import androidx.core.view.ViewCompat;
import app.organicmaps.R;
import app.organicmaps.sdk.routing.RoutingController;
import app.organicmaps.sdk.transit.JourneysView;
import app.organicmaps.sdk.transit.TransitJourneys;
import app.organicmaps.util.UiUtils;
import app.organicmaps.widget.TransitStyle;
import com.google.android.material.button.MaterialButton;
import com.google.android.material.textview.MaterialTextView;
import java.text.SimpleDateFormat;
import java.util.ArrayList;
import java.util.List;
import java.util.Locale;
import java.util.concurrent.TimeUnit;

/// The journeys with timetables, instead of the route of OpenStreetMap, at the bottom of the route plan.
final class JourneysPanelController implements TransitJourneys.Listener
{
  // Of the height of the screen; the rest of the list scrolls.
  private static final float LIST_MAX_PART = 0.28f;

  // What a journey keeps when it is only refreshed: its rides, without their delays.
  private record RideKey(@NonNull String networkId, @NonNull String line, @NonNull String from, @NonNull String to,
                         long scheduledDepartureUtc)
  {}

  private record ShownRow(@NonNull List<RideKey> key, @NonNull JourneyFormatter.Row row) {}

  @NonNull
  private final View mPanel;
  @NonNull
  private final Runnable mOnTurn;
  @NonNull
  private final MaterialTextView mTime;
  @NonNull
  private final View mProgress;
  @NonNull
  private final ScrollView mScroll;
  @NonNull
  private final View mMessage;
  @NonNull
  private final MaterialTextView mMessageText;
  @NonNull
  private final LinearLayout mRows;
  @NonNull
  private final MaterialButton mNext;
  @NonNull
  private final MaterialTextView mWalk;
  @NonNull
  private final ViewTreeObserver.OnGlobalLayoutListener mLayoutListener = this::updateOpen;

  private boolean mIsStarted;
  private boolean mIsOpen;
  private boolean mIsSearching;

  /// onTurn runs when the journeys begin or cease to be what the route plan shows.
  JourneysPanelController(@NonNull View panel, @NonNull Runnable onTurn)
  {
    mPanel = panel;
    mOnTurn = onTurn;
    mTime = panel.findViewById(R.id.journeys_time);
    mProgress = panel.findViewById(R.id.journeys_progress);
    mScroll = panel.findViewById(R.id.journeys_scroll);
    mMessage = panel.findViewById(R.id.journeys_message);
    mMessageText = mMessage.findViewById(R.id.transit_message_text);
    mRows = panel.findViewById(R.id.journeys_rows);
    mNext = panel.findViewById(R.id.journeys_next);
    mWalk = panel.findViewById(R.id.journeys_walk);

    ViewCompat.setAccessibilityHeading(mTime, true);
    ViewCompat.setAccessibilityLiveRegion(mMessageText, ViewCompat.ACCESSIBILITY_LIVE_REGION_POLITE);
    final MaterialButton download = mMessage.findViewById(R.id.transit_message_action);
    download.setText(R.string.download);
    // A route that is built again asks for its maps.
    download.setOnClickListener(v -> RoutingController.get().rebuildPlan());
    mNext.setOnClickListener(v -> TransitJourneys.nativeShowNext());

    final Resources resources = panel.getResources();
    final float screenHeight = resources.getConfiguration().screenHeightDp * resources.getDisplayMetrics().density;
    ((ConstraintLayout.LayoutParams) mScroll.getLayoutParams()).matchConstraintMaxHeight =
        Math.round(screenHeight * LIST_MAX_PART);
  }

  void onStart()
  {
    mIsStarted = true;
    mPanel.getViewTreeObserver().addOnGlobalLayoutListener(mLayoutListener);
    TransitJourneys.nativeSetListener(this);
    onJourneysChanged();
  }

  void onStop()
  {
    mIsStarted = false;
    mPanel.getViewTreeObserver().removeOnGlobalLayoutListener(mLayoutListener);
    TransitJourneys.nativeSetListener(null);
    updateOpen();
  }

  @Override
  public void onJourneysChanged()
  {
    final boolean wasShown = UiUtils.isVisible(mPanel);
    if (refresh() != wasShown)
      mOnTurn.run();
  }

  /// False when the route plan has something else to show: no route, one in another mode, or no timetable for this one.
  boolean refresh()
  {
    final JourneysView view = TransitJourneys.nativeGet();
    final boolean isShown = hasContent(view);
    if (isShown)
      show(view);
    UiUtils.showIf(isShown, mPanel);
    updateOpen();
    return isShown;
  }

  // During the first search the route plan shows its progress as in the other modes: there may be no timetable at all.
  private static boolean hasContent(@NonNull JourneysView view)
  {
    return view.journeys.length > 0
 || (view.found != JourneysView.STATUS_IDLE && view.found != JourneysView.STATUS_NO_TIMETABLE);
  }

  // The panel may also be hidden with what is around it.
  private void updateOpen()
  {
    final boolean isOpen = mIsStarted && mPanel.isShown();
    if (isOpen == mIsOpen)
      return;
    mIsOpen = isOpen;
    TransitJourneys.nativeSetPanelOpen(isOpen);
  }

  // Every minute, and with each feed: a view is touched only when its content changes.
  private void show(@NonNull JourneysView view)
  {
    final long nowUtcSec = TimeUnit.MILLISECONDS.toSeconds(System.currentTimeMillis());
    final JourneyFormatter formatter = createFormatter();
    final Context context = mPanel.getContext();

    setText(mTime,
            view.timeKind == TransitJourneys.KIND_NOW
                ? context.getString(R.string.transit_journey_now)
                : context.getString(R.string.transit_journey_departure, formatter.time(view.timeUtc, nowUtcSec)));
    final boolean isSearching = view.status == JourneysView.STATUS_SEARCHING;
    mProgress.setVisibility(isSearching ? View.VISIBLE : View.INVISIBLE);

    final boolean isMapMissing = view.found == JourneysView.STATUS_MISSING_MAPS;
    String message = null;
    if (isMapMissing)
      message = context.getString(R.string.routing_download_maps_along);
    else if (view.found == JourneysView.STATUS_NO_JOURNEY)
      message = context.getString(R.string.transit_journey_none);
    else if (view.found == JourneysView.STATUS_READY && !isSearching)
      message = formatter.noneBefore(view, nowUtcSec);
    if (message != null)
      setText(mMessageText, message);
    UiUtils.showIf(message != null, mMessage);
    UiUtils.showIf(isMapMissing, mMessage, R.id.transit_message_action);

    showRows(view, formatter, nowUtcSec);

    mNext.setText(view.timeKind == TransitJourneys.KIND_ARRIVE ? R.string.transit_journey_earlier
                                                               : R.string.transit_journey_later);
    UiUtils.showIf(view.hasNext, mNext);
    if (view.walkOnly != null)
      setText(mWalk, context.getString(R.string.transit_journey_walk_only, formatter.duration(view.walkOnly)));
    UiUtils.showIf(view.walkOnly != null, mWalk);

    // The answer to a question of the user is another list.
    if (mIsSearching && !isSearching)
      mScroll.scrollTo(0, 0);
    mIsSearching = isSearching;
  }

  private void showRows(@NonNull JourneysView view, @NonNull JourneyFormatter formatter, long nowUtcSec)
  {
    for (int i = 0; i < view.journeys.length; ++i)
    {
      final List<RideKey> key = keyOf(view.journeys[i]);
      final int at = findRow(key, i);
      if (at < 0)
        mRows.addView(createRow(), i);
      else
        mRows.removeViews(i, at - i);
      showRow(mRows.getChildAt(i), new ShownRow(key, formatter.row(view.journeys[i], nowUtcSec)));
      mRows.getChildAt(i).setSelected(i == view.selected);
    }
    mRows.removeViews(view.journeys.length, mRows.getChildCount() - view.journeys.length);
  }

  private int findRow(@NonNull List<RideKey> key, int from)
  {
    for (int i = from; i < mRows.getChildCount(); ++i)
      if (((ShownRow) mRows.getChildAt(i).getTag()).key().equals(key))
        return i;
    return -1;
  }

  @NonNull
  private View createRow()
  {
    final View row = LayoutInflater.from(mRows.getContext()).inflate(R.layout.item_journey, mRows, false);
    row.setOnClickListener(v -> select(((ShownRow) v.getTag()).key()));
    return row;
  }

  // The list may have changed between what the user saw and the tap.
  private void select(@NonNull List<RideKey> key)
  {
    final JourneysView.Journey[] journeys = TransitJourneys.nativeGet().journeys;
    for (int i = 0; i < journeys.length; ++i)
    {
      if (keyOf(journeys[i]).equals(key))
      {
        TransitJourneys.nativeSelect(i);
        return;
      }
    }
  }

  @NonNull
  private static List<RideKey> keyOf(@NonNull JourneysView.Journey journey)
  {
    final List<RideKey> key = new ArrayList<>();
    for (JourneysView.Step step : journey.steps())
      if (step instanceof JourneysView.Ride ride)
        key.add(new RideKey(ride.networkId(), ride.shortName() + '\n' + ride.longName(), ride.from(), ride.to(),
                            ride.scheduledDepartureUtc()));
    return key;
  }

  private static void showRow(@NonNull View view, @NonNull ShownRow shown)
  {
    if (shown.equals(view.getTag()))
      return;
    view.setTag(shown);

    final JourneyFormatter.Row row = shown.row();
    view.setContentDescription(row.spoken());
    final MaterialTextView ends = view.findViewById(R.id.journey_ends);
    ends.setText(row.ends());
    final MaterialTextView duration = view.findViewById(R.id.journey_duration);
    duration.setText(row.duration());

    final ViewGroup pieces = view.findViewById(R.id.journey_pieces);
    pieces.removeAllViews();
    for (int i = 0; i < row.pieces().size(); ++i)
      addPiece(pieces, row.pieces().get(i), i + 1 < row.pieces().size() ? " ·" : "");
  }

  private static void addPiece(@NonNull ViewGroup pieces, @NonNull JourneyFormatter.Piece piece,
                               @NonNull String separator)
  {
    final Context context = pieces.getContext();
    final LayoutInflater inflater = LayoutInflater.from(context);
    if (piece instanceof JourneyFormatter.WalkPiece walk)
    {
      final MaterialTextView text = (MaterialTextView) inflater.inflate(R.layout.item_journey_walk, pieces, false);
      setText(text, walk.text() + separator);
      pieces.addView(text);
    }
    else if (piece instanceof JourneyFormatter.RidePiece ride)
    {
      final View item = inflater.inflate(R.layout.item_journey_ride, pieces, false);
      final MaterialTextView route = item.findViewById(R.id.transit_route);
      TransitStyle.showRoute(route, ride.line(), ride.color(), ride.textColor());
      route.setMaxWidth(TransitStyle.maxRouteWidth(context.getResources()));
      final SpannableStringBuilder time = new SpannableStringBuilder(ride.time());
      if (ride.realtime())
      {
        time.append(' ').append(TransitStyle.REALTIME_MARK);
        time.setSpan(new ForegroundColorSpan(TransitStyle.realtimeColor(context)), 0, time.length(),
                     Spannable.SPAN_EXCLUSIVE_EXCLUSIVE);
      }
      final MaterialTextView timeView = item.findViewById(R.id.journey_ride_time);
      timeView.setText(time.append(separator));
      pieces.addView(item);
    }
  }

  private static void setText(@NonNull TextView view, @NonNull String text)
  {
    if (!TextUtils.equals(view.getText(), text))
      view.setText(text);
  }

  @NonNull
  private JourneyFormatter createFormatter()
  {
    final Context context = mPanel.getContext();
    final JourneyFormatter.Texts texts = new JourneyFormatter.Texts(
        context.getString(R.string.minute), context.getString(R.string.hour),
        context.getString(R.string.transit_departures_tomorrow), context.getString(R.string.transit_journey_walk),
        context.getString(R.string.transit_journey_none_before), context.getString(R.string.transit_realtime),
        context.getString(R.string.transit_journey_spoken));
    final Locale locale = Locale.getDefault();
    return new JourneyFormatter(
        texts, DateFormat.getTimeFormat(context),
        new SimpleDateFormat(DateFormat.getBestDateTimePattern(locale, "EEEdMMM"), locale),
        context.getResources().getConfiguration().getLayoutDirection() == View.LAYOUT_DIRECTION_RTL);
  }
}

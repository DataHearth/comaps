package app.organicmaps.routing;

import android.annotation.SuppressLint;
import android.content.Context;
import android.content.res.Resources;
import android.graphics.Rect;
import android.os.Bundle;
import android.text.Spannable;
import android.text.SpannableStringBuilder;
import android.text.TextUtils;
import android.text.format.DateFormat;
import android.text.style.ForegroundColorSpan;
import android.text.style.StrikethroughSpan;
import android.view.LayoutInflater;
import android.view.View;
import android.view.ViewGroup;
import android.view.ViewTreeObserver;
import android.view.accessibility.AccessibilityNodeInfo;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;
import androidx.annotation.NonNull;
import androidx.annotation.Nullable;
import androidx.constraintlayout.widget.ConstraintLayout;
import androidx.core.view.ViewCompat;
import androidx.fragment.app.FragmentActivity;
import app.organicmaps.MwmApplication;
import app.organicmaps.R;
import app.organicmaps.sdk.routing.RoutingController;
import app.organicmaps.sdk.transit.JourneysView;
import app.organicmaps.sdk.transit.StopBoard;
import app.organicmaps.sdk.transit.TransitJourneys;
import app.organicmaps.sdk.transit.TransitNetworks;
import app.organicmaps.sdk.util.StringUtils;
import app.organicmaps.settings.SettingsActivity;
import app.organicmaps.util.ThemeUtils;
import app.organicmaps.util.UiUtils;
import app.organicmaps.widget.TransitAccessibility;
import app.organicmaps.widget.TransitAlertsView;
import app.organicmaps.widget.TransitMessages;
import app.organicmaps.widget.TransitRealtimeView;
import app.organicmaps.widget.TransitStyle;
import com.google.android.material.bottomsheet.BottomSheetBehavior;
import com.google.android.material.button.MaterialButton;
import com.google.android.material.textview.MaterialTextView;
import java.text.SimpleDateFormat;
import java.util.List;
import java.util.Locale;
import java.util.concurrent.TimeUnit;

/// The journeys with timetables, instead of the route of OpenStreetMap, at the bottom of the route plan.
final class JourneysPanelController implements TransitJourneys.Listener, TransitNetworks.Listener
{
  // Of the height of the screen; the rest of the list scrolls.
  private static final float LIST_MAX_PART = 0.28f;
  private static final float LIST_WITH_STEPS_MAX_PART = 0.42f;
  // Only for a name in very wide characters: what the end of the text says must stay in sight, and JourneySuggestions
  // bounds the name.
  private static final int NOTICE_MAX_LINES = 12;

  private static final String STATE_OPEN_JOURNEY = "open_journey";

  // steps are null when the detail is closed.
  private record ShownRow(@NonNull String key, boolean selected, @NonNull JourneyFormatter.Row row,
                          @Nullable List<JourneyFormatter.StepRow> steps, @NonNull List<StopBoard.Alert> alerts)
  {}

  @NonNull
  private final View mPanel;
  @NonNull
  private final View mRoutePlan;
  @NonNull
  private final FragmentActivity mActivity;
  @NonNull
  private final Runnable mOnTurn;
  @NonNull
  private final MaterialButton mTime;
  @NonNull
  private final View mProgress;
  @NonNull
  private final ScrollView mScroll;
  @NonNull
  private final TransitRealtimeView mRealtime;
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
  private final View mNotice;
  @NonNull
  private final View mNoticeMessage;
  @NonNull
  private final View mNoticeClose;
  @NonNull
  private final JourneySuggestions mSuggestions;
  @NonNull
  private final ViewTreeObserver.OnGlobalLayoutListener mLayoutListener = this::onLayout;
  @NonNull
  private final BottomSheetBehavior.BottomSheetCallback mPlacePageListener =
      new BottomSheetBehavior.BottomSheetCallback() {
        @Override
        public void onStateChanged(@NonNull View placePage, int newState)
        {
          onLayout();
        }

        @Override
        public void onSlide(@NonNull View placePage, float slideOffset)
        {
          updateOpen();
        }
      };
  @NonNull
  private final JourneyDetail mDetail = new JourneyDetail();
  @NonNull
  private final JourneyNetworks mNetworks = new JourneyNetworks();

  private boolean mIsStarted;
  private boolean mIsOpen;
  private boolean mHasContent;
  private boolean mIsSearching;

  /// routePlan is the bar above the map, or all that is beside the map with the panel in it. onTurn runs when the
  /// journeys begin or cease to be what the route plan shows.
  JourneysPanelController(@NonNull View panel, @NonNull View routePlan, @NonNull FragmentActivity activity,
                          @NonNull Runnable onTurn)
  {
    mPanel = panel;
    mRoutePlan = routePlan;
    mActivity = activity;
    mOnTurn = onTurn;
    mTime = panel.findViewById(R.id.journeys_time);
    mProgress = panel.findViewById(R.id.journeys_progress);
    mScroll = panel.findViewById(R.id.journeys_scroll);
    mRealtime = panel.findViewById(R.id.journeys_realtime);
    mMessage = panel.findViewById(R.id.journeys_message);
    mMessageText = mMessage.findViewById(R.id.transit_message_text);
    mRows = panel.findViewById(R.id.journeys_rows);
    mNext = panel.findViewById(R.id.journeys_next);
    mWalk = panel.findViewById(R.id.journeys_walk);
    mNotice = panel.findViewById(R.id.journeys_notice);
    mNoticeMessage = mNotice.findViewById(R.id.journeys_notice_message);
    mNoticeClose = mNotice.findViewById(R.id.journeys_notice_close);
    mSuggestions = new JourneySuggestions(MwmApplication.prefs(activity));

    ViewCompat.setAccessibilityHeading(mTime, true);
    // It changes only when the user asks for other journeys, and tells them that the list is another one.
    mTime.setAccessibilityLiveRegion(View.ACCESSIBILITY_LIVE_REGION_POLITE);
    ViewCompat.setAccessibilityLiveRegion(mMessageText, ViewCompat.ACCESSIBILITY_LIVE_REGION_POLITE);
    final MaterialTextView noticeText = mNoticeMessage.findViewById(R.id.transit_message_text);
    noticeText.setMaxLines(NOTICE_MAX_LINES);
    noticeText.setEllipsize(TextUtils.TruncateAt.END);
    final MaterialButton download = mMessage.findViewById(R.id.transit_message_action);
    download.setText(R.string.download);
    // A route that is built again asks for its maps.
    download.setOnClickListener(v -> RoutingController.get().rebuildPlan());
    mNext.setOnClickListener(v -> TransitJourneys.nativeShowNext());
    mTime.setOnClickListener(
        v -> JourneyTimeDialog.show(mActivity.getSupportFragmentManager(), TransitJourneys.nativeGet()));
  }

  void onStart()
  {
    mIsStarted = true;
    mPanel.getViewTreeObserver().addOnGlobalLayoutListener(mLayoutListener);
    placePageBehavior().addBottomSheetCallback(mPlacePageListener);
    TransitJourneys.nativeSetListener(this);
    TransitNetworks.addListener(this);
    onJourneysChanged();
  }

  void onStop()
  {
    mIsStarted = false;
    mPanel.getViewTreeObserver().removeOnGlobalLayoutListener(mLayoutListener);
    placePageBehavior().removeBottomSheetCallback(mPlacePageListener);
    TransitJourneys.nativeSetListener(null);
    TransitNetworks.removeListener(this);
    updateOpen();
  }

  void saveState(@NonNull Bundle outState)
  {
    outState.putString(STATE_OPEN_JOURNEY, mDetail.openKey());
  }

  void restoreState(@NonNull Bundle state)
  {
    mDetail.restore(state.getString(STATE_OPEN_JOURNEY));
    onJourneysChanged();
  }

  @Override
  public void onJourneysChanged()
  {
    final boolean hadContent = mHasContent;
    if (refresh() != hadContent)
      mOnTurn.run();
    // Once it is laid out.
    mPanel.post(this::frameJourney);
  }

  // How far the update of an expired network is. The journeys tell their own changes.
  @Override
  public void onNetworksChanged()
  {
    onJourneysChanged();
  }

  /// False when the route plan has something else to show: no route, one in another mode, or no timetable for this one.
  boolean refresh()
  {
    final JourneysView view = TransitJourneys.nativeGet();
    mHasContent = hasContent(view);
    mDetail.update(view);
    // Without journeys, what is left stays above what the route plan shows instead: a time that the user chose, which
    // can always be changed, and what there is to say of the networks.
    final boolean hasTime =
        mHasContent || (view.status != JourneysView.STATUS_IDLE && view.timeKind != TransitJourneys.KIND_NOW);
    final boolean hasNotice = showNotice(view);
    UiUtils.showIf(hasTime, mTime, mProgress, mScroll);
    if (hasTime)
      show(view);
    UiUtils.showIf(hasTime || hasNotice, mPanel);
    updateOpen();
    return mHasContent;
  }

  // During the first search the route plan shows its progress as in the other modes: there may be no timetable at all.
  private static boolean hasContent(@NonNull JourneysView view)
  {
    return view.journeys.length > 0
 || (view.found != JourneysView.STATUS_IDLE && view.found != JourneysView.STATUS_NO_TIMETABLE);
  }

  private void onLayout()
  {
    updateOpen();
    frameJourney();
  }

  private void updateOpen()
  {
    final boolean isOpen = mIsStarted && isPanelVisible();
    if (isOpen == mIsOpen)
      return;
    mIsOpen = isOpen;
    TransitJourneys.nativeSetPanelOpen(isOpen);
  }

  // The panel may also be hidden with what is around it, or under the place page.
  private boolean isPanelVisible()
  {
    final MapPart panel = partOf(mPanel);
    if (panel == null)
      return false;
    final MapPart placePage = partOf(placePage());
    return placePage == null || !placePage.contains(panel);
  }

  // The journey that waits to be shown is, in what the bar, the panel and the place page leave of the map.
  private void frameJourney()
  {
    if (!mIsOpen)
      return;
    final int placePageState = placePageBehavior().getState();
    if (placePageState == BottomSheetBehavior.STATE_DRAGGING || placePageState == BottomSheetBehavior.STATE_SETTLING)
      return;
    final MapPart map = partOf(mActivity.findViewById(R.id.map));
    if (map == null)
      return;
    MapPart free = map;
    for (View cover : new View[] {mRoutePlan, mActivity.findViewById(R.id.menu_frame), placePage()})
    {
      final MapPart covered = partOf(cover);
      if (covered != null)
        free = free.without(covered);
    }
    TransitJourneys.nativeFrameJourney(free.left() - map.left(), free.top() - map.top(), free.right() - map.left(),
                                       free.bottom() - map.top());
  }

  // Null when nothing of the view is on the screen.
  @Nullable
  private static MapPart partOf(@NonNull View view)
  {
    final Rect rect = new Rect();
    if (!view.isShown() || !view.getGlobalVisibleRect(rect))
      return null;
    return new MapPart(rect.left, rect.top, rect.right, rect.bottom);
  }

  @NonNull
  private View placePage()
  {
    return mActivity.findViewById(R.id.placepage);
  }

  @NonNull
  private BottomSheetBehavior<View> placePageBehavior()
  {
    return BottomSheetBehavior.from(placePage());
  }

  // Every minute, and with each feed: a view is touched only when its content changes.
  private void show(@NonNull JourneysView view)
  {
    final long nowUtcSec = TimeUnit.MILLISECONDS.toSeconds(System.currentTimeMillis());
    final JourneyFormatter formatter = createFormatter();
    final Context context = mPanel.getContext();

    setText(mTime, switch (view.timeKind) {
      case TransitJourneys.KIND_DEPART ->
        context.getString(R.string.transit_journey_departure, formatter.time(view.timeUtc, nowUtcSec));
      case TransitJourneys.KIND_ARRIVE ->
        context.getString(R.string.transit_journey_arrival, formatter.time(view.timeUtc, nowUtcSec));
      default -> context.getString(R.string.transit_journey_now);
    });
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

    if (mNetworks.update(view))
      mRealtime.reset();
    mRealtime.show(view.manualRefresh, view.realtimeAtUtc);
    showRows(view, formatter, nowUtcSec);

    mNext.setText(view.timeKind == TransitJourneys.KIND_ARRIVE ? R.string.transit_journey_earlier
                                                               : R.string.transit_journey_later);
    if (mIsSearching && !isSearching)
      moveScreenReaderToHeading();
    UiUtils.showIf(view.hasNext, mNext);
    if (view.walkOnly != null)
      setText(mWalk, context.getString(R.string.transit_journey_walk_only, formatter.duration(view.walkOnly)));
    UiUtils.showIf(view.walkOnly != null, mWalk);

    // The answer to a question of the user is another list.
    if (mIsSearching && !isSearching)
    {
      final String openKey = mDetail.openKey();
      if (openKey == null)
        mScroll.scrollTo(0, 0);
      else
        mScroll.post(() -> scrollTo(openKey));
    }
    mIsSearching = isSearching;
  }

  // Before the button is hidden or scrolled away: a screen reader would go on from anywhere.
  @SuppressLint("AccessibilityFocus")
  private void moveScreenReaderToHeading()
  {
    if (mNext.isAccessibilityFocused())
      mTime.performAccessibilityAction(AccessibilityNodeInfo.ACTION_ACCESSIBILITY_FOCUS, null);
  }

  private boolean showNotice(@NonNull JourneysView view)
  {
    final JourneySuggestions.Notice notice = mSuggestions.notice(view);
    boolean canClose = false;
    if (notice instanceof JourneySuggestions.Expired expired)
      TransitMessages.showExpired(mNoticeMessage, expired.network(), TransitNetworks.nativeGetNetworks());
    else if (notice instanceof JourneySuggestions.Suggestion suggestion)
    {
      TransitMessages.show(mNoticeMessage, mActivity.getString(R.string.transit_journey_suggest),
                           R.string.transit_networks_view,
                           v -> SettingsActivity.openTransitNetworks(mActivity, suggestion.map()));
      mNoticeClose.setOnClickListener(v -> {
        mSuggestions.close(suggestion.map());
        onJourneysChanged();
      });
      canClose = suggestion.canClose();
    }
    UiUtils.showIf(canClose, mNoticeClose);
    UiUtils.showIf(notice != null, mNotice);
    return notice != null;
  }

  private void showRows(@NonNull JourneysView view, @NonNull JourneyFormatter formatter, long nowUtcSec)
  {
    for (int i = 0; i < view.journeys.length; ++i)
    {
      final JourneysView.Journey journey = view.journeys[i];
      final String key = JourneyDetail.keyOf(journey);
      final int at = findRow(key, i);
      if (at < 0)
        mRows.addView(createRow(), i);
      else
        mRows.removeViews(i, at - i);
      final boolean isOpen = mDetail.isOpen(view, i);
      showRow(mRows.getChildAt(i), new ShownRow(key, i == view.selected, formatter.row(journey, nowUtcSec),
                                                isOpen ? formatter.steps(journey, nowUtcSec) : null,
                                                isOpen ? List.of(journey.alerts()) : List.of()));
    }
    mRows.removeViews(view.journeys.length, mRows.getChildCount() - view.journeys.length);
    limitHeight(mDetail.openKey() != null ? LIST_WITH_STEPS_MAX_PART : LIST_MAX_PART);
  }

  private void limitHeight(float partOfScreen)
  {
    final Resources resources = mPanel.getResources();
    final float screenHeight = resources.getConfiguration().screenHeightDp * resources.getDisplayMetrics().density;
    final int maxHeight = Math.round(screenHeight * partOfScreen);
    final ConstraintLayout.LayoutParams params = (ConstraintLayout.LayoutParams) mScroll.getLayoutParams();
    if (params.matchConstraintMaxHeight == maxHeight)
      return;
    params.matchConstraintMaxHeight = maxHeight;
    mScroll.setLayoutParams(params);
  }

  private int findRow(@NonNull String key, int from)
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
    // The row speaks for them. ChipGroup ignores this attribute in a layout (Material 1.7.0).
    row.findViewById(R.id.journey_pieces)
        .setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_NO_HIDE_DESCENDANTS);
    row.setOnClickListener(v -> onRowClick(((ShownRow) v.getTag()).key()));
    return row;
  }

  private void onRowClick(@NonNull String key)
  {
    // The list may have changed between what the user saw and the tap.
    final JourneysView view = TransitJourneys.nativeGet();
    for (int i = 0; i < view.journeys.length; ++i)
    {
      if (!JourneyDetail.keyOf(view.journeys[i]).equals(key))
        continue;
      if (mDetail.onTap(view, i))
        TransitJourneys.nativeSelect(i);
      else
        onJourneysChanged();
      if (mDetail.openKey() != null)
        mScroll.post(() -> scrollTo(key));
      return;
    }
  }

  // The steps of the last journey would open below what is visible.
  private void scrollTo(@NonNull String key)
  {
    final int at = findRow(key, 0);
    if (at >= 0)
      mScroll.smoothScrollTo(0, mRows.getTop() + mRows.getChildAt(at).getTop());
  }

  private static void showRow(@NonNull View view, @NonNull ShownRow shown)
  {
    if (shown.equals(view.getTag()))
      return;
    view.setTag(shown);
    view.setSelected(shown.selected());
    if (shown.selected())
      TransitAccessibility.showExpandable(view, shown.steps() != null);
    else
      TransitAccessibility.clearExpandable(view);

    final JourneyFormatter.Row row = shown.row();
    view.setContentDescription(row.spoken());
    final MaterialTextView broken = view.findViewById(R.id.journey_broken);
    UiUtils.setTextAndHideIfEmpty(broken, row.broken());
    final MaterialTextView ends = view.findViewById(R.id.journey_ends);
    ends.setText(row.ends());
    final MaterialTextView duration = view.findViewById(R.id.journey_duration);
    duration.setText(row.duration());

    final ViewGroup pieces = view.findViewById(R.id.journey_pieces);
    pieces.removeAllViews();
    for (int i = 0; i < row.pieces().size(); ++i)
      addPiece(pieces, row.pieces().get(i), i + 1 < row.pieces().size() ? " ·" : "");

    final TransitAlertsView alerts = view.findViewById(R.id.journey_alerts);
    if (shown.steps() == null)
      alerts.reset();
    else
      alerts.show(shown.alerts());
    showSteps(view.findViewById(R.id.journey_steps), shown.steps());
  }

  private static void showSteps(@NonNull ViewGroup views, @Nullable List<JourneyFormatter.StepRow> steps)
  {
    UiUtils.showIf(steps != null, views);
    final int count = steps == null ? 0 : steps.size();
    while (views.getChildCount() < count)
      LayoutInflater.from(views.getContext()).inflate(R.layout.item_journey_step, views);
    views.removeViews(count, views.getChildCount() - count);
    for (int i = 0; i < count; ++i)
      showStep(views.getChildAt(i), steps.get(i));
  }

  private static void showStep(@NonNull View view, @NonNull JourneyFormatter.StepRow step)
  {
    TransitAccessibility.showAlone(view);
    view.setContentDescription(step.spoken());

    final MaterialTextView time = view.findViewById(R.id.journey_step_time);
    time.setText(timeText(view.getContext(), step.time(), step.realtime(), !step.broken().isEmpty()));
    final MaterialTextView route = view.findViewById(R.id.transit_route);
    if (!step.line().isEmpty())
      showRoute(route, step.line(), step.color(), step.textColor());
    UiUtils.showIf(!step.line().isEmpty(), route);
    final MaterialTextView broken = view.findViewById(R.id.journey_step_broken);
    UiUtils.setTextAndHideIfEmpty(broken, step.broken());
    final MaterialTextView text = view.findViewById(R.id.journey_step_text);
    text.setText(step.text());
    final MaterialTextView note = view.findViewById(R.id.journey_step_note);
    UiUtils.setTextAndHideIfEmpty(note, step.note());
  }

  private static void showRoute(@NonNull MaterialTextView view, @NonNull String line, int color, int textColor)
  {
    TransitStyle.showRoute(view, line, color, textColor);
    view.setMaxWidth(TransitStyle.maxRouteWidth(view.getResources()));
  }

  @NonNull
  private static SpannableStringBuilder timeText(@NonNull Context context, @NonNull String time, boolean realtime,
                                                 boolean broken)
  {
    final SpannableStringBuilder text = new SpannableStringBuilder(time);
    if (broken)
    {
      text.setSpan(new StrikethroughSpan(), 0, text.length(), Spannable.SPAN_EXCLUSIVE_EXCLUSIVE);
      text.setSpan(new ForegroundColorSpan(ThemeUtils.getColor(context, androidx.appcompat.R.attr.colorError)), 0,
                   text.length(), Spannable.SPAN_EXCLUSIVE_EXCLUSIVE);
    }
    else if (realtime)
    {
      text.append(' ').append(TransitStyle.REALTIME_MARK);
      text.setSpan(new ForegroundColorSpan(TransitStyle.realtimeColor(context)), 0, text.length(),
                   Spannable.SPAN_EXCLUSIVE_EXCLUSIVE);
    }
    return text;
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
      showRoute(item.findViewById(R.id.transit_route), ride.line(), ride.color(), ride.textColor());
      final MaterialTextView time = item.findViewById(R.id.journey_ride_time);
      time.setText(timeText(context, ride.time(), ride.realtime(), ride.broken()).append(separator));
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
        context.getString(R.string.transit_journey_spoken), context.getString(R.string.transit_journey_step_walk),
        context.getString(R.string.transit_journey_step_direction),
        context.getString(R.string.transit_journey_step_alight),
        context.getString(R.string.transit_journey_step_alight_unnamed),
        context.getString(R.string.transit_journey_step_arrival), context.getString(R.string.transit_journey_missed),
        context.getString(R.string.transit_journey_cancelled),
        n
        -> context.getResources().getQuantityString(R.plurals.transit_journey_step_stops, n, n),
        meters -> StringUtils.nativeFormatDistance(meters).toString(context));
    final Locale locale = Locale.getDefault();
    return new JourneyFormatter(
        texts, DateFormat.getTimeFormat(context),
        new SimpleDateFormat(DateFormat.getBestDateTimePattern(locale, "EEEdMMM"), locale),
        context.getResources().getConfiguration().getLayoutDirection() == View.LAYOUT_DIRECTION_RTL);
  }
}

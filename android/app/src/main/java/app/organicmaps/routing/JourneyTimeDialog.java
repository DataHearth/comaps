package app.organicmaps.routing;

import android.app.Dialog;
import android.os.Bundle;
import androidx.annotation.NonNull;
import androidx.annotation.Nullable;
import androidx.annotation.StringRes;
import androidx.fragment.app.DialogFragment;
import androidx.fragment.app.FragmentManager;
import app.organicmaps.R;
import app.organicmaps.sdk.transit.JourneysView;
import app.organicmaps.sdk.transit.TransitJourneys;
import app.organicmaps.sdk.util.DateUtils;
import com.google.android.material.datepicker.CalendarConstraints;
import com.google.android.material.datepicker.CompositeDateValidator;
import com.google.android.material.datepicker.DateValidatorPointBackward;
import com.google.android.material.datepicker.DateValidatorPointForward;
import com.google.android.material.datepicker.MaterialDatePicker;
import com.google.android.material.dialog.MaterialAlertDialogBuilder;
import com.google.android.material.timepicker.MaterialTimePicker;
import com.google.android.material.timepicker.TimeFormat;
import java.time.LocalDate;
import java.time.LocalTime;
import java.time.ZoneId;
import java.util.List;
import java.util.concurrent.TimeUnit;

/// When to travel: now, or at a time that two pickers ask for. It stays, hidden, while they are open: made again with
/// the activity, they lose their listeners, and it gives them back with what was already chosen.
public final class JourneyTimeDialog extends DialogFragment
{
  private static final String TAG = JourneyTimeDialog.class.getName();
  private static final String DAY_PICKER = "day";
  private static final String TIME_PICKER = "time";

  private static final String ARG_KIND = "kind";
  private static final String ARG_LAST_DAY = "last_day";

  private static final String STATE_KIND = "chosen_kind";
  private static final String STATE_DAY = "chosen_day";

  private int mKind;
  private long mDay;

  static void show(@NonNull FragmentManager manager, @NonNull JourneysView view)
  {
    if (manager.isStateSaved() || manager.findFragmentByTag(TAG) != null)
      return;
    final Bundle args = new Bundle();
    args.putInt(ARG_KIND, view.timeKind);
    args.putInt(ARG_LAST_DAY, view.lastDay);
    final JourneyTimeDialog dialog = new JourneyTimeDialog();
    dialog.setArguments(args);
    dialog.showNow(manager, TAG);
  }

  /// timetablesLastDay is JourneysView.lastDay.
  @NonNull
  static LocalDate lastDay(int timetablesLastDay, @NonNull LocalDate today)
  {
    final LocalDate day = LocalDate.ofEpochDay(timetablesLastDay);
    return day.isAfter(today) ? day : today;
  }

  static long toUtcSec(@NonNull LocalDate day, int hour, int minute, @NonNull ZoneId zone)
  {
    return day.atTime(hour, minute).atZone(zone).toEpochSecond();
  }

  @Override
  public void onCreate(@Nullable Bundle savedInstanceState)
  {
    super.onCreate(savedInstanceState);
    if (savedInstanceState == null)
      return;
    mKind = savedInstanceState.getInt(STATE_KIND);
    mDay = savedInstanceState.getLong(STATE_DAY);
    final FragmentManager pickers = getChildFragmentManager();
    if (pickers.findFragmentByTag(DAY_PICKER) instanceof MaterialDatePicker<?> picker)
      listen(picker);
    if (pickers.findFragmentByTag(TIME_PICKER) instanceof MaterialTimePicker picker)
      listen(picker);
  }

  @Override
  public void onStart()
  {
    super.onStart();
    if (!getChildFragmentManager().getFragments().isEmpty())
      requireDialog().hide();
  }

  @Override
  public void onSaveInstanceState(@NonNull Bundle outState)
  {
    super.onSaveInstanceState(outState);
    outState.putInt(STATE_KIND, mKind);
    outState.putLong(STATE_DAY, mDay);
  }

  @NonNull
  @Override
  public Dialog onCreateDialog(@Nullable Bundle savedInstanceState)
  {
    // In the order of TransitJourneys.KIND_*.
    final String[] kinds = {getString(R.string.transit_journey_now), getString(R.string.transit_journey_depart_at),
                            getString(R.string.transit_journey_arrive_by)};
    // Another kind of list would close the dialog at the first tap.
    return new MaterialAlertDialogBuilder(requireContext())
        .setSingleChoiceItems(kinds, requireArguments().getInt(ARG_KIND), (dialog, kind) -> onKindChosen(kind))
        .create();
  }

  private void onKindChosen(int kind)
  {
    if (kind == TransitJourneys.KIND_NOW)
    {
      finish(kind, 0);
      return;
    }
    mKind = kind;
    requireDialog().hide();
    pickDay();
  }

  private void pickDay()
  {
    final LocalDate today = LocalDate.now();
    final long first = toPickerMs(today);
    final long last = toPickerMs(lastDay(requireArguments().getInt(ARG_LAST_DAY), today));
    final CalendarConstraints days =
        new CalendarConstraints.Builder()
            .setStart(first)
            .setEnd(last)
            .setValidator(CompositeDateValidator.allOf(
                List.of(DateValidatorPointForward.from(first), DateValidatorPointBackward.before(last))))
            .build();
    final MaterialDatePicker<Long> picker = MaterialDatePicker.Builder.datePicker()
                                                .setTheme(R.style.MwmTheme_MaterialDatePicker)
                                                .setTitleText(title())
                                                .setCalendarConstraints(days)
                                                .setSelection(first)
                                                .build();
    listen(picker);
    picker.show(getChildFragmentManager(), DAY_PICKER);
  }

  private void pickTime()
  {
    final LocalTime now = LocalTime.now();
    final MaterialTimePicker picker =
        new MaterialTimePicker.Builder()
            .setTitleText(title())
            .setTimeFormat(DateUtils.is24HourFormat(requireContext()) ? TimeFormat.CLOCK_24H : TimeFormat.CLOCK_12H)
            .setTheme(R.style.MwmTheme_MaterialTimePicker)
            .setHour(now.getHour())
            .setMinute(now.getMinute())
            .build();
    listen(picker);
    picker.show(getChildFragmentManager(), TIME_PICKER);
  }

  private void listen(@NonNull MaterialDatePicker<?> picker)
  {
    picker.addOnPositiveButtonClickListener(day -> {
      mDay = TimeUnit.MILLISECONDS.toDays((Long) day);
      pickTime();
    });
    picker.addOnNegativeButtonClickListener(v -> dismiss());
    picker.addOnCancelListener(dialog -> dismiss());
  }

  private void listen(@NonNull MaterialTimePicker picker)
  {
    picker.addOnPositiveButtonClickListener(v
                                            -> finish(mKind, toUtcSec(LocalDate.ofEpochDay(mDay), picker.getHour(),
                                                                      picker.getMinute(), ZoneId.systemDefault())));
    picker.addOnNegativeButtonClickListener(v -> dismiss());
    picker.addOnCancelListener(dialog -> dismiss());
  }

  private void finish(int kind, long utcSec)
  {
    // The route may have been closed meanwhile: the next one starts from now.
    if (TransitJourneys.nativeGet().status != JourneysView.STATUS_IDLE)
      TransitJourneys.nativeSetTime(kind, utcSec);
    dismiss();
  }

  @StringRes
  private int title()
  {
    return mKind == TransitJourneys.KIND_ARRIVE ? R.string.transit_journey_arrive_by
                                                : R.string.transit_journey_depart_at;
  }

  // The day picker knows days by their midnight in UTC.
  private static long toPickerMs(@NonNull LocalDate day)
  {
    return TimeUnit.DAYS.toMillis(day.toEpochDay());
  }
}

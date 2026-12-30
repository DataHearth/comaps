package app.organicmaps.widget;

import android.content.Context;
import android.text.TextUtils;
import android.text.format.DateFormat;
import android.view.View;
import androidx.annotation.NonNull;
import androidx.annotation.Nullable;
import androidx.annotation.StringRes;
import app.organicmaps.R;
import app.organicmaps.sdk.transit.StopBoard;
import app.organicmaps.sdk.transit.TransitNetwork;
import app.organicmaps.sdk.transit.TransitNetworks;
import app.organicmaps.settings.TransitNetworksAdapter;
import app.organicmaps.util.UiUtils;
import com.google.android.material.button.MaterialButton;
import com.google.android.material.textview.MaterialTextView;
import java.util.Objects;
import java.util.TimeZone;
import java.util.concurrent.TimeUnit;

/// What there is to say of the timetables of a stop or of a journey, with what the user can do about it. The views are
/// those of R.layout.item_transit_message.
public final class TransitMessages
{
  static final int UPDATE_IDLE = 0;
  static final int UPDATE_WORKING = 1;
  static final int UPDATE_FAILED = 2;

  private TransitMessages() {}

  public static void show(@NonNull View view, @NonNull String text)
  {
    show(view, text, 0, null);
  }

  /// action is the text of the button.
  public static void show(@NonNull View view, @NonNull String text, @StringRes int action,
                          @Nullable View.OnClickListener onAction)
  {
    final MaterialTextView message = view.findViewById(R.id.transit_message_text);
    TransitAccessibility.showAlone(message);
    if (!TextUtils.equals(message.getText(), text))
      message.setText(text);
    final MaterialButton button = view.findViewById(R.id.transit_message_action);
    if (onAction != null)
    {
      button.setText(action);
      button.setOnClickListener(onAction);
    }
    UiUtils.showIf(onAction != null, button);
  }

  /// With the button that updates the network, or how far its update is.
  public static void showExpired(@NonNull View view, @NonNull StopBoard.Expired expired,
                                 @NonNull TransitNetwork[] networks)
  {
    final Context context = view.getContext();
    final String text = context.getString(R.string.transit_departures_expired, expired.networkName(),
                                          formatDate(context, expired.validToDays()));
    final View.OnClickListener update = v -> TransitNetworks.nativeUpdate(expired.networkId());
    switch (updateState(networks, expired.networkId()))
    {
    case UPDATE_WORKING -> show(view, text + "\n" + context.getString(R.string.transit_network_working));
    case UPDATE_FAILED ->
    {
      final int status = Objects.requireNonNull(findNetwork(networks, expired.networkId())).lastStatus;
      show(view, text + "\n" + context.getString(TransitNetworksAdapter.errorMessage(status)),
           R.string.transit_network_retry, update);
    }
    default -> show(view, text, R.string.transit_network_update, update);
    }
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

  @NonNull
  private static String formatDate(@NonNull Context context, int days)
  {
    final java.text.DateFormat format = DateFormat.getMediumDateFormat(context);
    format.setTimeZone(TimeZone.getTimeZone("UTC"));
    return format.format(TimeUnit.DAYS.toMillis(days));
  }
}

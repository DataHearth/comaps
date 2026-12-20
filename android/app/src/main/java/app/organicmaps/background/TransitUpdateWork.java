package app.organicmaps.background;

import android.content.Context;
import androidx.annotation.NonNull;
import androidx.preference.PreferenceManager;
import androidx.work.Constraints;
import androidx.work.ExistingPeriodicWorkPolicy;
import androidx.work.NetworkType;
import androidx.work.PeriodicWorkRequest;
import androidx.work.WorkManager;
import androidx.work.Worker;
import androidx.work.WorkerParameters;
import app.organicmaps.MwmApplication;
import app.organicmaps.R;
import app.organicmaps.sdk.transit.TransitNetworks;
import app.organicmaps.sdk.util.log.Logger;
import java.util.concurrent.TimeUnit;

public class TransitUpdateWork extends Worker
{
  private static final String TAG = TransitUpdateWork.class.getSimpleName();
  private static final String WORK_NAME = "TransitUpdate";

  private final Context mContext;
  private final WorkerParameters mWorkerParameters;

  public TransitUpdateWork(@NonNull Context context, @NonNull WorkerParameters workerParams)
  {
    super(context, workerParams);
    mContext = context;
    mWorkerParameters = workerParams;
  }

  public static void schedule(@NonNull Context context)
  {
    final boolean onMobileData = PreferenceManager.getDefaultSharedPreferences(context).getBoolean(
        context.getString(R.string.pref_transit_update_mobile), false);
    schedule(context, onMobileData);
  }

  public static void schedule(@NonNull Context context, boolean onMobileData)
  {
    final Constraints constraints =
        new Constraints.Builder()
            .setRequiredNetworkType(onMobileData ? NetworkType.CONNECTED : NetworkType.UNMETERED)
            .build();
    final PeriodicWorkRequest request =
        new PeriodicWorkRequest.Builder(TransitUpdateWork.class, 24, TimeUnit.HOURS).setConstraints(constraints).build();
    WorkManager.getInstance(context).enqueueUniquePeriodicWork(WORK_NAME, ExistingPeriodicWorkPolicy.UPDATE, request);
  }

  @NonNull
  @Override
  public Result doWork()
  {
    if (!MwmApplication.from(mContext).getOrganicMaps().arePlatformAndCoreInitialized())
    {
      Logger.w(TAG, "Application is not initialized, ignoring " + mWorkerParameters);
      return Result.failure();
    }
    final int updated = TransitNetworks.nativeCheckUpdatesSync();
    Logger.i(TAG, "Transit networks checked, " + updated + " updated");
    return Result.success();
  }
}

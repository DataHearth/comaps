#include <jni.h>

#include "app/organicmaps/sdk/Framework.hpp"
#include "app/organicmaps/sdk/core/jni_helper.hpp"

#include "map/transit_networks_manager.hpp"

#include "base/timer.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace
{
jobject ToJavaRow(JNIEnv * env, timetable::BoardRow const & row)
{
  static jclass const clazz = jni::GetGlobalClassRef(env, "app/organicmaps/sdk/transit/StopBoard$Row");
  static jmethodID const ctor = jni::GetConstructorID(env, clazz,
                                                      "(Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;II"
                                                      "Ljava/lang/String;[JZ)V");

  jni::TScopedLocalRef const networkId(env, jni::ToJavaString(env, row.m_networkId));
  jni::TScopedLocalRef const shortName(env, jni::ToJavaString(env, row.m_route.m_shortName));
  jni::TScopedLocalRef const longName(env, jni::ToJavaString(env, row.m_route.m_longName));
  jni::TScopedLocalRef const headsign(env, jni::ToJavaString(env, row.m_headsign));
  std::vector<jlong> times;
  times.reserve(row.m_departures.size());
  for (timetable::BoardDeparture const & departure : row.m_departures)
    times.push_back(static_cast<jlong>(departure.m_timeUtc));
  jni::ScopedLocalRef<jlongArray> const departures(env, env->NewLongArray(static_cast<jsize>(times.size())));
  env->SetLongArrayRegion(departures.get(), 0, static_cast<jsize>(times.size()), times.data());
  // Route colors are RGB; Android colors carry an alpha byte.
  constexpr uint32_t kOpaque = 0xFF000000;
  return env->NewObject(clazz, ctor, networkId.get(), shortName.get(), longName.get(),
                        static_cast<jint>(kOpaque | row.m_route.m_color),
                        static_cast<jint>(kOpaque | row.m_route.m_textColor), headsign.get(), departures.get(),
                        static_cast<jboolean>(row.m_nextDay));
}

jobject ToJavaExpired(JNIEnv * env, timetable::ExpiredNetwork const & expired)
{
  static jclass const clazz = jni::GetGlobalClassRef(env, "app/organicmaps/sdk/transit/StopBoard$Expired");
  static jmethodID const ctor = jni::GetConstructorID(env, clazz, "(Ljava/lang/String;Ljava/lang/String;I)V");

  jni::TScopedLocalRef const id(env, jni::ToJavaString(env, expired.m_networkId));
  jni::TScopedLocalRef const name(env, jni::ToJavaString(env, expired.m_networkName));
  return env->NewObject(clazz, ctor, id.get(), name.get(), static_cast<jint>(expired.m_validTo.ToDays()));
}

jobject ToJavaStopBoard(JNIEnv * env, TransitNetworksManager::Board const & board)
{
  static jclass const clazz = jni::GetGlobalClassRef(env, "app/organicmaps/sdk/transit/StopBoard");
  static jmethodID const ctor = jni::GetConstructorID(env, clazz,
                                                      "(I[Lapp/organicmaps/sdk/transit/StopBoard$Row;"
                                                      "[Lapp/organicmaps/sdk/transit/StopBoard$Expired;Z)V");
  static jclass const rowClazz = jni::GetGlobalClassRef(env, "app/organicmaps/sdk/transit/StopBoard$Row");
  static jclass const expiredClazz = jni::GetGlobalClassRef(env, "app/organicmaps/sdk/transit/StopBoard$Expired");

  jni::TScopedLocalObjectArrayRef const rows(env, jni::ToJavaArray(env, rowClazz, board.m_board.m_rows, ToJavaRow));
  jni::TScopedLocalObjectArrayRef const expired(
      env, jni::ToJavaArray(env, expiredClazz, board.m_board.m_expired, ToJavaExpired));
  return env->NewObject(clazz, ctor, static_cast<jint>(board.m_board.m_status), rows.get(), expired.get(),
                        static_cast<jboolean>(board.m_suggestInstall));
}

// The device's tz database: an id it does not know comes back as "GMT", for which the device default is used instead.
timetable::UtcOffsetFn JavaUtcOffset(JNIEnv * env)
{
  return [env](std::string const & timezone, int64_t utcSec)
  {
    static jclass const clazz = jni::GetGlobalClassRef(env, "java/util/TimeZone");
    static jmethodID const getTimeZone =
        jni::GetStaticMethodID(env, clazz, "getTimeZone", "(Ljava/lang/String;)Ljava/util/TimeZone;");
    static jmethodID const getDefault = jni::GetStaticMethodID(env, clazz, "getDefault", "()Ljava/util/TimeZone;");
    static jmethodID const getId = env->GetMethodID(clazz, "getID", "()Ljava/lang/String;");
    static jmethodID const getOffset = env->GetMethodID(clazz, "getOffset", "(J)I");

    jni::TScopedLocalRef const id(env, jni::ToJavaString(env, timezone));
    jni::TScopedLocalRef zone(env, env->CallStaticObjectMethod(clazz, getTimeZone, id.get()));
    jni::TScopedLocalRef const zoneId(env, env->CallObjectMethod(zone.get(), getId));
    if (jni::ToNativeString(env, static_cast<jstring>(zoneId.get())) != timezone)
      zone.reset(env->CallStaticObjectMethod(clazz, getDefault));
    return static_cast<int32_t>(env->CallIntMethod(zone.get(), getOffset, static_cast<jlong>(utcSec * 1000)) / 1000);
  };
}
}  // namespace

extern "C"
{
JNIEXPORT jobject JNICALL Java_app_organicmaps_sdk_transit_TransitDepartures_nativeGetForSelection(JNIEnv * env, jclass)
{
  CHECK(g_framework, ("Framework isn't created yet!"));
  ::Framework & frm = *g_framework->NativeFramework();
  auto const stop = frm.GetPlacePageMapStop();
  if (!stop)
    return nullptr;
  return ToJavaStopBoard(env, frm.GetTransitNetworks().GetBoard(*stop, static_cast<int64_t>(base::SecondsSinceEpoch()),
                                                                JavaUtcOffset(env)));
}
}

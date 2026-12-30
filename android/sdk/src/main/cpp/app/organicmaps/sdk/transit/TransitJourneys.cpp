#include <jni.h>

#include "app/organicmaps/sdk/Framework.hpp"
#include "app/organicmaps/sdk/core/jni_helper.hpp"
#include "app/organicmaps/sdk/transit/JavaTransitMessages.hpp"
#include "app/organicmaps/sdk/transit/JavaTransitText.hpp"

#include "map/transit/journey_display.hpp"
#include "map/transit_journeys.hpp"

#include "timetable/journey.hpp"
#include "timetable/timetable.hpp"

#include "geometry/rect2d.hpp"

#include "base/assert.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace
{
using JourneyNetworks = std::vector<TransitNetworksManager::JourneyNetwork>;

// As in TransitJourneys.java.
enum TimeKind : jint
{
  Now = 0,
  Depart = 1,
  Arrive = 2
};

TransitJourneys & Journeys()
{
  CHECK(g_framework, ("Framework isn't created yet!"));
  auto * journeys = g_framework->NativeFramework()->GetTransitJourneys();
  CHECK(journeys, ());
  return *journeys;
}

jobject ToJavaWalk(JNIEnv * env, uint32_t sec, double distanceM, bool isEstimated)
{
  static jclass const clazz = jni::GetGlobalClassRef(env, "app/organicmaps/sdk/transit/JourneysView$Walk");
  static jmethodID const ctor = jni::GetConstructorID(env, clazz, "(IIZ)V");
  return env->NewObject(clazz, ctor, static_cast<jint>(sec < 60 ? 0 : (sec + 59) / 60), static_cast<jint>(distanceM),
                        static_cast<jboolean>(isEstimated));
}

// |ride| is one that |data| was found for.
jobject ToJavaRide(JNIEnv * env, timetable::JourneyRide const & ride, JourneyRideData const & data,
                   JourneyNetworks const & networks)
{
  static jclass const clazz = jni::GetGlobalClassRef(env, "app/organicmaps/sdk/transit/JourneysView$Ride");
  static jmethodID const ctor =
      jni::GetConstructorID(env, clazz,
                            "(Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;IILjava/lang/String;"
                            "Ljava/lang/String;Ljava/lang/String;IJJJJZZZZI)V");

  auto const & tt = data.m_timetable;
  jni::TScopedLocalRef const networkId(env, jni::ToJavaString(env, networks[ride.m_network].m_id));
  jni::TScopedLocalRef const shortName(env, ToJavaShortName(env, data.m_route));
  jni::TScopedLocalRef const longName(env, ToJavaName(env, data.m_route.m_longName));
  jni::TScopedLocalRef const headsign(env, ToJavaName(env, tt.Headsign(data.m_trip)));
  jni::TScopedLocalRef const from(env, ToJavaName(env, tt.StopName(data.m_stops.front().m_stop)));
  jni::TScopedLocalRef const to(env, ToJavaName(env, tt.StopName(data.m_stops.back().m_stop)));
  return env->NewObject(clazz, ctor, networkId.get(), shortName.get(), longName.get(),
                        ToJavaColor(data.m_route.m_color), ToJavaColor(data.m_route.m_textColor), headsign.get(),
                        from.get(), to.get(), static_cast<jint>(data.m_stops.size() - 1),
                        static_cast<jlong>(ride.m_departureUtc), static_cast<jlong>(ride.m_scheduledDepartureUtc),
                        static_cast<jlong>(ride.m_arrivalUtc), static_cast<jlong>(ride.m_scheduledArrivalUtc),
                        static_cast<jboolean>(ride.m_realtimeDeparture), static_cast<jboolean>(ride.m_realtimeArrival),
                        static_cast<jboolean>(ride.m_approximateDeparture),
                        static_cast<jboolean>(ride.m_approximateArrival), static_cast<jint>(ride.m_break));
}

jobject ToJavaJourney(JNIEnv * env, TransitJourneys::Shown const & shown, JourneyNetworks const & networks)
{
  static jclass const clazz = jni::GetGlobalClassRef(env, "app/organicmaps/sdk/transit/JourneysView$Journey");
  static jmethodID const ctor = jni::GetConstructorID(env, clazz,
                                                      "(JJI[Lapp/organicmaps/sdk/transit/JourneysView$Step;"
                                                      "[Lapp/organicmaps/sdk/transit/StopBoard$Alert;)V");
  static jclass const stepClazz = jni::GetGlobalClassRef(env, "app/organicmaps/sdk/transit/JourneysView$Step");
  static jclass const alertClazz = jni::GetGlobalClassRef(env, "app/organicmaps/sdk/transit/StopBoard$Alert");

  auto const & journey = shown.m_journey;
  struct Step
  {
    timetable::JourneyWalk const * m_walk;
    timetable::JourneyRide const * m_ride;
    std::optional<JourneyRideData> m_data;
  };
  std::vector<Step> steps;
  for (size_t i = 0; i < std::max(journey.m_walks.size(), journey.m_rides.size()); ++i)
  {
    if (i < journey.m_walks.size())
      steps.push_back({&journey.m_walks[i], nullptr, {}});
    if (i >= journey.m_rides.size())
      continue;
    if (auto const data = FindRide(journey.m_rides[i], networks))
      steps.push_back({nullptr, &journey.m_rides[i], data});
  }
  jni::TScopedLocalObjectArrayRef const jSteps(
      env, jni::ToJavaArray(env, stepClazz, steps, [&networks](JNIEnv * env, Step const & step)
  {
    return step.m_walk ? ToJavaWalk(env, step.m_walk->m_sec, step.m_walk->m_distanceM, step.m_walk->m_estimated)
                       : ToJavaRide(env, *step.m_ride, *step.m_data, networks);
  }));
  jni::TScopedLocalObjectArrayRef const alerts(env, jni::ToJavaArray(env, alertClazz, shown.m_alerts, ToJavaAlert));
  return env->NewObject(clazz, ctor, static_cast<jlong>(journey.m_departureUtc),
                        static_cast<jlong>(journey.m_arrivalUtc), static_cast<jint>(shown.m_break), jSteps.get(),
                        alerts.get());
}

jint ToJavaTimeKind(TransitJourneys::View const & view)
{
  if (view.m_now)
    return TimeKind::Now;
  return view.m_time.m_kind == timetable::JourneyTime::Kind::ArriveBy ? TimeKind::Arrive : TimeKind::Depart;
}

jobject ToJavaJourneysView(JNIEnv * env, TransitJourneys::View const & view)
{
  static jclass const clazz = jni::GetGlobalClassRef(env, "app/organicmaps/sdk/transit/JourneysView");
  static jmethodID const ctor = jni::GetConstructorID(env, clazz,
                                                      "(IIZIJ[Lapp/organicmaps/sdk/transit/JourneysView$Journey;IZ"
                                                      "Lapp/organicmaps/sdk/transit/JourneysView$Walk;ZI"
                                                      "[Lapp/organicmaps/sdk/transit/StopBoard$Expired;"
                                                      "[Ljava/lang/String;ZJ)V");
  static jclass const journeyClazz = jni::GetGlobalClassRef(env, "app/organicmaps/sdk/transit/JourneysView$Journey");
  static jclass const expiredClazz = jni::GetGlobalClassRef(env, "app/organicmaps/sdk/transit/StopBoard$Expired");

  auto const found = view.m_untoldResult == TransitJourneys::Status::Idle ? view.m_found : view.m_untoldResult;
  jni::TScopedLocalObjectArrayRef const journeys(
      env,
      jni::ToJavaArray(env, journeyClazz, view.m_journeys, [&view](JNIEnv * env, TransitJourneys::Shown const & shown)
  { return ToJavaJourney(env, shown, view.m_networks); }));
  jni::TScopedLocalRef const walkOnly(
      env, view.m_walkOnly ? ToJavaWalk(env, view.m_walkOnly->m_sec, view.m_walkOnly->m_distanceM, false) : nullptr);
  jni::TScopedLocalObjectArrayRef const expired(env,
                                                jni::ToJavaArray(env, expiredClazz, view.m_expired, ToJavaExpired));
  jni::TScopedLocalObjectArrayRef const maps(env, jni::ToJavaStringArray(env, view.m_mapsWithSuggestions));
  return env->NewObject(clazz, ctor, static_cast<jint>(view.m_status), static_cast<jint>(found),
                        static_cast<jboolean>(view.m_found != TransitJourneys::Status::NoTimetable),
                        ToJavaTimeKind(view), static_cast<jlong>(view.m_time.m_utc), journeys.get(),
                        static_cast<jint>(view.m_selected), static_cast<jboolean>(view.m_isSelectedByUser),
                        walkOnly.get(), static_cast<jboolean>(view.m_hasNext),
                        static_cast<jint>(view.m_lastDay ? view.m_lastDay->ToDays() : 0), expired.get(), maps.get(),
                        static_cast<jboolean>(view.m_manualRefresh), static_cast<jlong>(view.m_realtimeAtUtc));
}
}  // namespace

extern "C"
{
JNIEXPORT jobject JNICALL Java_app_organicmaps_sdk_transit_TransitJourneys_nativeGet(JNIEnv * env, jclass)
{
  return ToJavaJourneysView(env, Journeys().Get());
}

JNIEXPORT void JNICALL Java_app_organicmaps_sdk_transit_TransitJourneys_nativeSelect(JNIEnv *, jclass, jint index)
{
  if (index >= 0)
    Journeys().Select(static_cast<size_t>(index));
}

JNIEXPORT void JNICALL Java_app_organicmaps_sdk_transit_TransitJourneys_nativeShowNext(JNIEnv *, jclass)
{
  Journeys().ShowNext();
}

JNIEXPORT void JNICALL Java_app_organicmaps_sdk_transit_TransitJourneys_nativeSetTime(JNIEnv *, jclass, jint kind,
                                                                                      jlong utc)
{
  using Kind = timetable::JourneyTime::Kind;
  switch (kind)
  {
  case TimeKind::Now: Journeys().SetTime({}); break;
  case TimeKind::Depart: Journeys().SetTime(timetable::JourneyTime{Kind::DepartAt, utc}); break;
  case TimeKind::Arrive: Journeys().SetTime(timetable::JourneyTime{Kind::ArriveBy, utc}); break;
  }
}

JNIEXPORT void JNICALL Java_app_organicmaps_sdk_transit_TransitJourneys_nativeSetPanelOpen(JNIEnv *, jclass,
                                                                                           jboolean open)
{
  Journeys().SetPanelOpen(open);
}

JNIEXPORT void JNICALL Java_app_organicmaps_sdk_transit_TransitJourneys_nativeFrameJourney(JNIEnv *, jclass, jint left,
                                                                                           jint top, jint right,
                                                                                           jint bottom)
{
  g_framework->NativeFramework()->GetRoutingManager().FrameJourney(m2::RectD(left, top, right, bottom));
}

JNIEXPORT void JNICALL Java_app_organicmaps_sdk_transit_TransitJourneys_nativeSetListener(JNIEnv *, jclass,
                                                                                          jobject listener)
{
  if (listener == nullptr)
  {
    Journeys().SetListener({});
    return;
  }
  Journeys().SetListener([listener = jni::make_global_ref(listener)]
  {
    JNIEnv * env = jni::GetEnv();
    env->CallVoidMethod(*listener, jni::GetMethodID(env, *listener, "onJourneysChanged", "()V"));
  });
}
}

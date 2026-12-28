#include <jni.h>

#include "app/organicmaps/sdk/Framework.hpp"
#include "app/organicmaps/sdk/core/jni_helper.hpp"
#include "app/organicmaps/sdk/transit/JavaTransitText.hpp"

#include "map/transit_networks_manager.hpp"

#include <functional>
#include <memory>
#include <string>

namespace
{
TransitNetworksManager & Manager()
{
  CHECK(g_framework, ("Framework isn't created yet!"));
  return g_framework->NativeFramework()->GetTransitNetworks();
}

jobject ToJavaTransitNetwork(JNIEnv * env, TransitNetworksManager::Item const & item)
{
  static jclass const clazz = jni::GetGlobalClassRef(env, "app/organicmaps/sdk/transit/TransitNetwork");
  static jmethodID const ctor = jni::GetConstructorID(env, clazz,
                                                      "(Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;"
                                                      "Ljava/lang/String;Ljava/lang/String;[Ljava/lang/String;"
                                                      "IZZZZII[I[I)V");

  jni::TScopedLocalRef const id(env, jni::ToJavaString(env, item.m_info.m_id));
  jni::TScopedLocalRef const name(env, ToJavaName(env, item.m_info.m_name));
  jni::TScopedLocalRef const license(env, ToJavaName(env, item.m_info.m_license));
  jni::TScopedLocalRef const licenseUrl(env, jni::ToJavaString(env, item.m_info.m_licenseUrl));
  jni::TScopedLocalRef const url(env, jni::ToJavaString(env, item.m_info.m_url));
  jni::TScopedLocalObjectArrayRef const localMaps(env, jni::ToJavaStringArray(env, item.m_localMaps));
  auto const keyCount = static_cast<jsize>(item.m_realtimeKeys.size());
  jni::TScopedLocalIntArrayRef const realtimeAccess(env, env->NewIntArray(keyCount));
  jni::TScopedLocalIntArrayRef const realtimeKeyState(env, env->NewIntArray(keyCount));
  for (jsize i = 0; i < keyCount; ++i)
  {
    auto const access = static_cast<jint>(item.m_realtimeKeys[i].m_access);
    auto const state = static_cast<jint>(item.m_realtimeKeys[i].m_state);
    env->SetIntArrayRegion(realtimeAccess.get(), i, 1, &access);
    env->SetIntArrayRegion(realtimeKeyState.get(), i, 1, &state);
  }
  return env->NewObject(clazz, ctor, id.get(), name.get(), license.get(), licenseUrl.get(), url.get(), localMaps.get(),
                        static_cast<jint>(item.m_state), static_cast<jboolean>(item.m_installed),
                        static_cast<jboolean>(item.m_custom), static_cast<jboolean>(item.m_suggested),
                        static_cast<jboolean>(item.m_expired), static_cast<jint>(item.m_validTo.ToDays()),
                        static_cast<jint>(item.m_lastStatus), realtimeAccess.get(), realtimeKeyState.get());
}

void NetworksChanged(std::shared_ptr<jobject> const & listener)
{
  JNIEnv * env = jni::GetEnv();
  env->CallVoidMethod(*listener, jni::GetMethodID(env, *listener, "onNetworksChanged", "()V"));
}
}  // namespace

extern "C"
{
JNIEXPORT jobjectArray JNICALL Java_app_organicmaps_sdk_transit_TransitNetworks_nativeGetNetworks(JNIEnv * env, jclass)
{
  static jclass const clazz = jni::GetGlobalClassRef(env, "app/organicmaps/sdk/transit/TransitNetwork");
  return jni::ToJavaArray(env, clazz, Manager().GetItems(), ToJavaTransitNetwork);
}

JNIEXPORT jboolean JNICALL Java_app_organicmaps_sdk_transit_TransitNetworks_nativeHasSuggestionsFor(JNIEnv * env,
                                                                                                    jclass,
                                                                                                    jstring countryId)
{
  return static_cast<jboolean>(Manager().HasSuggestionsFor(jni::ToNativeString(env, countryId)));
}

JNIEXPORT jobjectArray JNICALL Java_app_organicmaps_sdk_transit_TransitNetworks_nativeTakeRemovedWithMaps(JNIEnv * env,
                                                                                                          jclass)
{
  return jni::ToJavaStringArray(env, Manager().TakeRemovedWithMaps());
}

JNIEXPORT void JNICALL Java_app_organicmaps_sdk_transit_TransitNetworks_nativeInstall(JNIEnv * env, jclass, jstring id)
{
  Manager().Install(jni::ToNativeString(env, id));
}

JNIEXPORT void JNICALL Java_app_organicmaps_sdk_transit_TransitNetworks_nativeUpdate(JNIEnv * env, jclass, jstring id)
{
  Manager().Update(jni::ToNativeString(env, id));
}

JNIEXPORT void JNICALL Java_app_organicmaps_sdk_transit_TransitNetworks_nativeRemove(JNIEnv * env, jclass, jstring id)
{
  Manager().Remove(jni::ToNativeString(env, id));
}

JNIEXPORT void JNICALL Java_app_organicmaps_sdk_transit_TransitNetworks_nativeRename(JNIEnv * env, jclass, jstring id,
                                                                                     jstring name)
{
  Manager().Rename(jni::ToNativeString(env, id), jni::ToNativeString(env, name));
}

JNIEXPORT void JNICALL Java_app_organicmaps_sdk_transit_TransitNetworks_nativeAddCustom(JNIEnv * env, jclass,
                                                                                        jstring gtfsUrl)
{
  Manager().AddCustom(jni::ToNativeString(env, gtfsUrl));
}

JNIEXPORT jint JNICALL Java_app_organicmaps_sdk_transit_TransitNetworks_nativeCheckUpdatesSync(JNIEnv *, jclass)
{
  return static_cast<jint>(Manager().CheckUpdatesSync());
}

JNIEXPORT void JNICALL Java_app_organicmaps_sdk_transit_TransitNetworks_nativeSetRealtimePolicy(JNIEnv *, jclass,
                                                                                                jboolean enabled,
                                                                                                jboolean saveData)
{
  Manager().SetRealtimePolicy(enabled, saveData);
}

JNIEXPORT void JNICALL Java_app_organicmaps_sdk_transit_TransitNetworks_nativeSetRealtimeKey(JNIEnv * env, jclass,
                                                                                             jstring networkId,
                                                                                             jint access, jstring user,
                                                                                             jstring secret)
{
  using Access = timetable::RealtimeFeed::Access;
  if (access <= static_cast<jint>(Access::Open) || access > static_cast<jint>(Access::Query))
    return;
  Manager().SetRealtimeKey(jni::ToNativeString(env, networkId), static_cast<Access>(access),
                           jni::ToNativeString(env, user), jni::ToNativeString(env, secret));
}

JNIEXPORT void JNICALL Java_app_organicmaps_sdk_transit_TransitNetworks_nativeSetListener(JNIEnv *, jclass,
                                                                                          jobject listener)
{
  if (listener == nullptr)
  {
    Manager().SetListener(nullptr);
    return;
  }
  Manager().SetListener(std::bind(&NetworksChanged, jni::make_global_ref(listener)));
}
}

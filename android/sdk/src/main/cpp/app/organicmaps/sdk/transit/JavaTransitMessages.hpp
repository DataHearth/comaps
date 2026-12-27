#pragma once

#include <jni.h>

#include "app/organicmaps/sdk/core/jni_helper.hpp"
#include "app/organicmaps/sdk/transit/JavaTransitText.hpp"

#include "timetable/realtime_matcher.hpp"
#include "timetable/stop_board.hpp"

#include <cstddef>

inline jobject ToJavaExpired(JNIEnv * env, timetable::ExpiredNetwork const & expired)
{
  static jclass const clazz = jni::GetGlobalClassRef(env, "app/organicmaps/sdk/transit/StopBoard$Expired");
  static jmethodID const ctor = jni::GetConstructorID(env, clazz, "(Ljava/lang/String;Ljava/lang/String;I)V");

  jni::TScopedLocalRef const id(env, jni::ToJavaString(env, expired.m_networkId));
  jni::TScopedLocalRef const name(env, ToJavaName(env, expired.m_networkName));
  return env->NewObject(clazz, ctor, id.get(), name.get(), static_cast<jint>(expired.m_validTo.ToDays()));
}

inline jobject ToJavaAlert(JNIEnv * env, timetable::BoardAlert const & alert)
{
  static jclass const clazz = jni::GetGlobalClassRef(env, "app/organicmaps/sdk/transit/StopBoard$Alert");
  static jmethodID const ctor =
      jni::GetConstructorID(env, clazz, "(Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;)V");
  // The title is the whole text when the operator gives only one of them.
  size_t constexpr kMaxBytes = 10000;

  jni::TScopedLocalRef const networkId(env, jni::ToJavaString(env, alert.m_networkId));
  jni::TScopedLocalRef const title(env, ToJavaText(env, alert.m_title, kMaxBytes));
  jni::TScopedLocalRef const text(env, ToJavaText(env, alert.m_text, kMaxBytes));
  return env->NewObject(clazz, ctor, networkId.get(), title.get(), text.get());
}

#pragma once

#include "app/organicmaps/sdk/core/jni_helper.hpp"

#include "timetable/local_time.hpp"

#include <cstdint>
#include <string>

// The device's tz database: an id it does not know comes back as "GMT", for which the device default is used instead.
// Callable from any thread attached to the JVM.
inline timetable::UtcOffsetFn JavaUtcOffset()
{
  return [](std::string const & timezone, int64_t utcSec)
  {
    JNIEnv * env = jni::GetEnv();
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

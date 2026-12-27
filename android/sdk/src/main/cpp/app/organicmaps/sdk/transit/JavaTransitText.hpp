#pragma once

#include <jni.h>

#include <cstdint>
#include <iterator>
#include <string>
#include <string_view>

#include <utf8.h>

// Route colors are RGB; Android colors carry an alpha byte.
inline jint ToJavaColor(uint32_t rgb)
{
  return static_cast<jint>(0xFF000000 | rgb);
}

// A name from an archive that anyone may publish: NewStringUTF() aborts debuggable apps when it is not UTF-8, and a
// view would spend seconds measuring one without end.
inline jstring ToJavaName(JNIEnv * env, std::string_view name)
{
  size_t constexpr kMaxBytes = 500;
  if (name.size() > kMaxBytes)
  {
    size_t end = kMaxBytes;
    // Not in the middle of a character.
    while (end > 0 && (name[end] & 0xC0) == 0x80)
      --end;
    name = name.substr(0, end);
  }
  std::string valid;
  utf8::replace_invalid(name.begin(), name.end(), std::back_inserter(valid));
  auto const utf16 = utf8::utf8to16(valid);
  return env->NewString(reinterpret_cast<jchar const *>(utf16.data()), static_cast<jsize>(utf16.size()));
}

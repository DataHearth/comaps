#pragma once

#include "timetable/timetable.hpp"
#include "timetable/transit_mode.hpp"

#include <jni.h>

#include <cstddef>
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

// A text from an archive or a feed that anyone may publish: NewStringUTF() aborts debuggable apps when it is not UTF-8,
// and a view would spend seconds measuring one without end.
inline jstring ToJavaText(JNIEnv * env, std::string_view text, size_t maxBytes)
{
  if (text.size() > maxBytes)
  {
    size_t end = maxBytes;
    // Not in the middle of a character.
    while (end > 0 && (text[end] & 0xC0) == 0x80)
      --end;
    text = text.substr(0, end);
  }
  std::string valid;
  utf8::replace_invalid(text.begin(), text.end(), std::back_inserter(valid));
  auto const utf16 = utf8::utf8to16(valid);
  return env->NewString(reinterpret_cast<jchar const *>(utf16.data()), static_cast<jsize>(utf16.size()));
}

// Of a stop, a line or a network.
inline jstring ToJavaName(JNIEnv * env, std::string_view name)
{
  return ToJavaText(env, name, 500 /* maxBytes */);
}

// The symbol of its mode for a line without any name.
inline jstring ToJavaShortName(JNIEnv * env, timetable::Route const & route)
{
  bool const isNamed = !route.m_shortName.empty() || !route.m_longName.empty();
  return ToJavaName(env, isNamed ? route.m_shortName : timetable::SymbolOf(timetable::ModeOfRouteType(route.m_type)));
}

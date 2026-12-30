#include "timetable/realtime.hpp"

#include "base/string_utils.hpp"

#include <utf8/unchecked.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <iterator>

namespace timetable
{
namespace
{
std::string_view constexpr kLocalSuffix = "LOC";

// Elements that end a line in a browser: removing them without a blank would glue two words.
std::array<std::string_view, 21> constexpr kLineBreakingTags = {"br", "p",  "div", "li", "ul",    "ol",         "tr",
                                                                "td", "th", "h1",  "h2", "h3",    "h4",         "h5",
                                                                "h6", "hr", "dt",  "dd", "table", "blockquote", "pre"};

std::array<std::pair<std::string_view, std::string_view>, 6> constexpr kNamedEntities = {
    {{"amp", "&"}, {"lt", "<"}, {"gt", ">"}, {"quot", "\""}, {"apos", "'"}, {"nbsp", " "}}};

uint32_t constexpr kNoBreakSpace = 0xA0;
std::string_view constexpr kNoBreakSpaceUtf8 = "\xC2\xA0";

bool IsAsciiAlpha(char c)
{
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

bool IsAsciiAlnum(char c)
{
  return IsAsciiAlpha(c) || (c >= '0' && c <= '9');
}

// |text| starts with '<'. Length of the tag, 0 when this is a plain "less than".
size_t TagLength(std::string_view text, bool & breaksLine)
{
  size_t nameStart = 1;
  if (nameStart < text.size() && text[nameStart] == '/')
    ++nameStart;
  if (nameStart >= text.size() || !(IsAsciiAlpha(text[nameStart]) || text[nameStart] == '!'))
    return 0;
  size_t const end = text.find('>', nameStart);
  if (end == std::string_view::npos)
    return 0;

  size_t nameEnd = nameStart;
  while (nameEnd < end && IsAsciiAlnum(text[nameEnd]))
    ++nameEnd;
  std::string name(text.substr(nameStart, nameEnd - nameStart));
  strings::AsciiToLower(name);
  breaksLine = std::ranges::find(kLineBreakingTags, name) != kLineBreakingTags.end();
  return end + 1;
}

// |text| starts with '&'. Length of the entity, 0 when this is a plain ampersand.
size_t DecodeEntity(std::string_view text, std::string & out)
{
  size_t constexpr kMaxEntityLength = 12;
  size_t const end = text.substr(0, kMaxEntityLength).find(';');
  if (end == std::string_view::npos)
    return 0;
  std::string_view const body = text.substr(1, end - 1);

  if (!body.starts_with('#'))
  {
    auto const it = std::ranges::find(kNamedEntities, body, [](auto const & entity) { return entity.first; });
    if (it == kNamedEntities.end())
      return 0;
    out += it->second;
    return end + 1;
  }

  bool const isHex = body.size() > 1 && (body[1] == 'x' || body[1] == 'X');
  std::string_view const digits = body.substr(isHex ? 2 : 1);
  uint32_t code = 0;
  auto const parsed = std::from_chars(digits.data(), digits.data() + digits.size(), code, isHex ? 16 : 10);
  bool const isSurrogate = code >= 0xD800 && code <= 0xDFFF;
  if (digits.empty() || parsed.ec != std::errc() || parsed.ptr != digits.data() + digits.size() || code == 0 ||
      code > 0x10FFFF || isSurrogate)
  {
    return 0;
  }

  if (code == kNoBreakSpace)
    out += ' ';
  else
    utf8::unchecked::append(code, std::back_inserter(out));
  return end + 1;
}

bool IsBlank(char c)
{
  return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v';
}
}  // namespace

std::string_view TechnicalId(std::string_view ref)
{
  std::string_view last, beforeLast;
  while (true)
  {
    size_t const colon = ref.find(':');
    std::string_view const component = ref.substr(0, colon);
    if (!component.empty())
    {
      beforeLast = last;
      last = component;
    }
    if (colon == std::string_view::npos)
      break;
    ref.remove_prefix(colon + 1);
  }
  return last == kLocalSuffix && !beforeLast.empty() ? beforeLast : last;
}

bool SameRef(std::string_view a, std::string_view b)
{
  if (a == b)
    return true;
  auto const id = TechnicalId(a);
  return !id.empty() && id == TechnicalId(b);
}

std::string CleanAlertText(std::string_view text)
{
  std::string decoded;
  decoded.reserve(text.size());
  while (!text.empty())
  {
    size_t consumed = 0;
    if (text.front() == '<')
    {
      bool breaksLine = false;
      consumed = TagLength(text, breaksLine);
      if (breaksLine)
        decoded += ' ';
    }
    else if (text.front() == '&')
    {
      consumed = DecodeEntity(text, decoded);
    }
    else if (text.starts_with(kNoBreakSpaceUtf8))
    {
      decoded += ' ';
      consumed = kNoBreakSpaceUtf8.size();
    }

    if (consumed == 0)
    {
      decoded += text.front();
      consumed = 1;
    }
    text.remove_prefix(consumed);
  }

  std::string result;
  result.reserve(decoded.size());
  for (char const c : decoded)
    if (!IsBlank(c))
      result += c;
    else if (!result.empty() && result.back() != ' ')
      result += ' ';
  if (!result.empty() && result.back() == ' ')
    result.pop_back();
  return result;
}
}  // namespace timetable

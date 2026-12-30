#include "timetable/name_match.hpp"

#include "base/string_utils.hpp"

#include <algorithm>
#include <set>
#include <string>
#include <unordered_map>
#include <unordered_set>

namespace timetable
{
namespace
{
bool IsSeparator(strings::UniChar c)
{
  if (c < 0x80)
    return !(('a' <= c && c <= 'z') || ('0' <= c && c <= '9'));
  // Latin-1 punctuation and symbols (« » · ×), then General Punctuation (’ – — …).
  return c < 0xC0 || c == 0xD7 || c == 0xF7 || (0x2000 <= c && c <= 0x206F);
}

bool IsCombiningMark(strings::UniChar c)
{
  return 0x0300 <= c && c <= 0x036F;
}

std::set<std::string> Words(std::string_view name)
{
  static std::unordered_set<std::string> const kDropped = {"de", "du", "des", "la",  "le", "les", "l",
                                                           "d",  "a",  "au",  "aux", "en", "et"};
  static std::unordered_map<std::string, std::string> const kAbbreviations = {
      {"st", "saint"},        {"ste", "sainte"},      {"ch", "chemin"}, {"av", "avenue"}, {"ctre", "centre"},
      {"cial", "commercial"}, {"lot", "lotissement"}, {"pl", "place"},  {"rte", "route"}};

  strings::UniString text;
  for (strings::UniChar const c : strings::MakeUniString(name))
  {
    // NFKD has no decomposition for the œ ligature.
    if (c == 0x0152 || c == 0x0153)
    {
      text.push_back('o');
      text.push_back('e');
    }
    else
    {
      text.push_back(c);
    }
  }
  strings::MakeLowerCaseInplace(text);
  strings::NormalizeInplace(text);

  std::set<std::string> words;
  strings::UniString word;
  auto const flush = [&]
  {
    std::string w = strings::ToUtf8(word);
    word.clear();
    if (w.empty() || kDropped.contains(w))
      return;
    auto const it = kAbbreviations.find(w);
    words.insert(it == kAbbreviations.end() ? std::move(w) : it->second);
  };
  for (strings::UniChar const c : text)
  {
    if (IsCombiningMark(c))
      continue;
    if (IsSeparator(c))
      flush();
    else
      word.push_back(c);
  }
  flush();
  return words;
}
}  // namespace

bool AreNamesCompatible(std::string_view a, std::string_view b)
{
  auto const wordsA = Words(a);
  auto const wordsB = Words(b);
  if (wordsA.empty() || wordsB.empty())
    return false;
  return std::includes(wordsA.begin(), wordsA.end(), wordsB.begin(), wordsB.end()) ||
         std::includes(wordsB.begin(), wordsB.end(), wordsA.begin(), wordsA.end());
}
}  // namespace timetable

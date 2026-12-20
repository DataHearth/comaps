#include "timetable/network_name.hpp"

#include "base/string_utils.hpp"

#include <algorithm>
#include <map>

namespace timetable
{
namespace
{
size_t constexpr kMinPrefixLength = 3;
size_t constexpr kMaxJoinedNames = 3;

bool IsWordChar(strings::UniChar c)
{
  return c >= 0x80 || (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

strings::UniString FirstWord(strings::UniString const & lowered)
{
  auto const begin = std::find_if(lowered.begin(), lowered.end(), IsWordChar);
  auto const end = std::find_if_not(begin, lowered.end(), IsWordChar);
  return strings::UniString(begin, end);
}

bool IsWordBoundary(strings::UniString const & s, size_t i)
{
  return i == 0 || i == s.size() || !IsWordChar(s[i - 1]) || !IsWordChar(s[i]);
}

// |names| and |lowered| are parallel; the result keeps the case of the first name.
std::string CommonWordPrefix(std::vector<strings::UniString> const & names,
                             std::vector<strings::UniString> const & lowered)
{
  size_t end = 0;
  auto const sameAt = [&lowered](size_t i)
  {
    return std::all_of(lowered.begin(), lowered.end(),
                       [&](auto const & s) { return i < s.size() && s[i] == lowered.front()[i]; });
  };
  while (sameAt(end))
    ++end;
  while (end > 0 &&
         !std::all_of(lowered.begin(), lowered.end(), [&](auto const & s) { return IsWordBoundary(s, end); }))
    --end;

  auto const & first = names.front();
  size_t begin = 0;
  while (begin < end && !IsWordChar(first[begin]))
    ++begin;
  while (end > begin && !IsWordChar(first[end - 1]))
    --end;
  return strings::ToUtf8(strings::UniString(first.begin() + begin, first.begin() + end));
}
}  // namespace

std::string NetworkDisplayName(std::vector<std::string> const & agencyNames, std::vector<size_t> const & routeCounts)
{
  std::vector<std::string> unique;
  std::vector<size_t> routes;
  for (size_t i = 0; i < agencyNames.size(); ++i)
  {
    auto const & name = agencyNames[i];
    if (name.empty())
      continue;
    size_t const count = i < routeCounts.size() ? routeCounts[i] : 0;
    if (auto const it = std::find(unique.begin(), unique.end(), name); it != unique.end())
    {
      routes[it - unique.begin()] += count;
      continue;
    }
    unique.push_back(name);
    routes.push_back(count);
  }
  if (unique.empty())
    return {};
  if (unique.size() == 1)
    return unique.front();
  if (std::all_of(routes.begin(), routes.end(), [](size_t n) { return n == 0; }))
    routes.assign(routes.size(), 1);

  struct Group
  {
    std::vector<size_t> m_members;
    size_t m_weight = 0;
  };
  std::vector<strings::UniString> names, lowered;
  std::map<strings::UniString, Group> byFirstWord;
  size_t total = 0;
  for (size_t i = 0; i < unique.size(); ++i)
  {
    names.push_back(strings::MakeUniString(unique[i]));
    lowered.push_back(strings::MakeLowerCase(names.back()));
    auto & group = byFirstWord[FirstWord(lowered.back())];
    group.m_members.push_back(i);
    group.m_weight += routes[i];
    total += routes[i];
  }

  auto const largest = std::max_element(byFirstWord.begin(), byFirstWord.end(), [](auto const & a, auto const & b)
  { return a.second.m_weight < b.second.m_weight; });
  if (!largest->first.empty() && 2 * largest->second.m_weight > total)
  {
    auto const & members = largest->second.m_members;
    if (members.size() == 1)
      return unique[members.front()];
    std::vector<strings::UniString> groupNames, groupLowered;
    for (size_t const i : members)
    {
      groupNames.push_back(names[i]);
      groupLowered.push_back(lowered[i]);
    }
    names = std::move(groupNames);
    lowered = std::move(groupLowered);
  }

  auto const prefix = CommonWordPrefix(names, lowered);
  if (strings::MakeUniString(prefix).size() >= kMinPrefixLength)
    return prefix;

  if (unique.size() <= kMaxJoinedNames)
    return strings::JoinStrings(unique, ", ");
  return unique[0] + ", " + unique[1] + " +" + strings::to_string(unique.size() - 2);
}
}  // namespace timetable

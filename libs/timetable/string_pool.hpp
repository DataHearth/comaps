#pragma once

#include "base/assert.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace timetable
{
// Strings stored end to end, for many short strings that are rarely read: a std::string each would cost 32 bytes
// plus a heap block for the longer ones.
class StringPool
{
public:
  uint32_t Add(std::string_view s)
  {
    m_chars.append(s);
    m_ends.push_back(static_cast<uint32_t>(m_chars.size()));
    return static_cast<uint32_t>(m_ends.size() - 1);
  }

  std::string_view operator[](uint32_t i) const
  {
    ASSERT_LESS(i, m_ends.size(), ());
    uint32_t const begin = i == 0 ? 0 : m_ends[i - 1];
    return std::string_view(m_chars).substr(begin, m_ends[i] - begin);
  }

  size_t Size() const { return m_ends.size(); }

  void ShrinkToFit()
  {
    m_chars.shrink_to_fit();
    m_ends.shrink_to_fit();
  }

private:
  std::string m_chars;
  std::vector<uint32_t> m_ends;
};
}  // namespace timetable

#include "timetable/csv_stream.hpp"

#include <utility>

namespace timetable
{
namespace
{
constexpr std::string_view kBom = "\xEF\xBB\xBF";

std::string_view Trim(std::string_view s)
{
  while (!s.empty() && (s.front() == ' ' || s.front() == '\t'))
    s.remove_prefix(1);
  while (!s.empty() && (s.back() == ' ' || s.back() == '\t'))
    s.remove_suffix(1);
  return s;
}
}  // namespace

CsvStream::CsvStream(RowFn onRow) : m_onRow(std::move(onRow)) {}

void CsvStream::Feed(char const * data, size_t size)
{
  for (size_t i = 0; i < size; ++i)
    OnChar(data[i]);
}

void CsvStream::Finish()
{
  if (!m_field.empty() || !m_fields.empty())
    EndRow();
  m_state = State::Plain;
}

int CsvStream::ColumnIndex(std::string_view name) const
{
  auto const it = m_columns.find(std::string(name));
  return it == m_columns.end() ? -1 : it->second;
}

size_t CsvStream::RowCount() const
{
  return m_rowCount;
}

void CsvStream::OnChar(char c)
{
  if (m_state == State::QuoteInQuoted)
  {
    if (c == '"')
    {
      m_field += '"';
      m_state = State::Quoted;
      return;
    }
    m_state = State::Plain;
  }

  if (m_state == State::Quoted)
  {
    if (c == '"')
      m_state = State::QuoteInQuoted;
    else
      m_field += c;
    return;
  }

  switch (c)
  {
  case '"':
    if (m_field.empty())
    {
      m_state = State::Quoted;
      m_quoted = true;
    }
    else
    {
      m_field += c;
    }
    break;
  case ' ':
  case '\t':
    if (!m_field.empty() || m_quoted)
      m_field += c;
    break;
  case ',': EndField(); break;
  case '\n': EndRow(); break;
  case '\r': break;
  default:
    m_field += c;
    // Dropped here rather than when the header is trimmed: a quote only opens a field that is still empty.
    if (!m_haveHeader && m_fields.empty() && m_field == kBom)
      m_field.clear();
    break;
  }
}

void CsvStream::EndField()
{
  while (!m_quoted && !m_field.empty() && (m_field.back() == ' ' || m_field.back() == '\t'))
    m_field.pop_back();
  m_fields.push_back(std::move(m_field));
  m_field.clear();
  m_quoted = false;
}

void CsvStream::EndRow()
{
  if (m_fields.empty() && m_field.empty())
  {
    m_quoted = false;
    return;
  }

  EndField();

  if (!m_haveHeader)
  {
    for (size_t i = 0; i < m_fields.size(); ++i)
      m_columns.emplace(std::string(Trim(m_fields[i])), static_cast<int>(i));
    m_width = m_fields.size();
    m_haveHeader = true;
  }
  else
  {
    m_fields.resize(m_width);
    m_views.assign(m_fields.begin(), m_fields.end());
    m_onRow(m_views);
    ++m_rowCount;
  }
  m_fields.clear();
}
}  // namespace timetable

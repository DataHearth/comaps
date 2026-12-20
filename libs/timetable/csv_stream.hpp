#pragma once

#include <cstddef>
#include <functional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace timetable
{
class CsvStream
{
public:
  // Called once per data row; |fields| is indexed like the header.
  using RowFn = std::function<void(std::vector<std::string_view> const & fields)>;

  explicit CsvStream(RowFn onRow);

  void Feed(char const * data, size_t size);
  void Finish();

  // -1 if the column is absent. Valid as soon as the first data row is delivered.
  int ColumnIndex(std::string_view name) const;
  size_t RowCount() const;

private:
  enum class State
  {
    Plain,
    Quoted,
    QuoteInQuoted,
  };

  void OnChar(char c);
  void EndField();
  void EndRow();

  RowFn m_onRow;
  State m_state = State::Plain;
  std::string m_field;
  // Set once m_field opened with a quote; its spaces are then kept.
  bool m_quoted = false;
  std::vector<std::string> m_fields;
  std::vector<std::string_view> m_views;
  std::unordered_map<std::string, int> m_columns;
  size_t m_width = 0;
  bool m_haveHeader = false;
  size_t m_rowCount = 0;
};
}  // namespace timetable

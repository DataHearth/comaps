#include "testing/testing.hpp"

#include "timetable/csv_stream.hpp"

#include <string>
#include <vector>

namespace csv_stream_tests
{
using namespace timetable;

std::vector<std::vector<std::string>> Parse(std::string const & text, size_t chunkSize)
{
  std::vector<std::vector<std::string>> rows;
  CsvStream csv([&rows](std::vector<std::string_view> const & fields)
  { rows.emplace_back(fields.begin(), fields.end()); });
  for (size_t i = 0; i < text.size(); i += chunkSize)
    csv.Feed(text.data() + i, std::min(chunkSize, text.size() - i));
  csv.Finish();
  return rows;
}

UNIT_TEST(CsvStream_Basic)
{
  auto const rows = Parse("a,b\n1,2\n3,4\n", 1024);
  TEST_EQUAL(rows.size(), 2, ());
  TEST_EQUAL(rows[1][1], "4", ());
}

UNIT_TEST(CsvStream_QuotesBomCrlfAndMissingFinalNewline)
{
  auto const rows = Parse(
      "\xEF\xBB\xBF"
      "id,name\r\n1,\"Rue A, quai 2\"\r\n2,\"Dit \"\"B\"\"\"",
      1024);
  TEST_EQUAL(rows.size(), 2, ());
  TEST_EQUAL(rows[0][1], "Rue A, quai 2", ());
  TEST_EQUAL(rows[1][1], "Dit \"B\"", ());
}

UNIT_TEST(CsvStream_ChunkBoundaries)
{
  std::string const text = "id,name\n1,\"a,b\"\n22,cc\n";
  for (size_t chunk = 1; chunk <= text.size(); ++chunk)
    TEST_EQUAL(Parse(text, chunk), Parse(text, 1024), (chunk));
}

UNIT_TEST(CsvStream_ShortRowAndEmptyLines)
{
  auto const rows = Parse("a,b,c\n1\n\n4,5,6\n", 1024);
  TEST_EQUAL(rows.size(), 2, ());
  TEST_EQUAL(rows[0].size(), 3, ());
  TEST_EQUAL(rows[0][2], "", ());
}

UNIT_TEST(CsvStream_TrimsUnquotedValues)
{
  auto const rows = Parse("a, b\n 1 ,\" x \"\n", 1024);
  TEST_EQUAL(rows.size(), 1, ());
  TEST_EQUAL(rows[0][0], "1", ());
  TEST_EQUAL(rows[0][1], " x ", ());
}

UNIT_TEST(CsvStream_ColumnIndex)
{
  CsvStream csv([](auto const &) {});
  std::string const text = "stop_id, stop_name\nx,y\n";
  csv.Feed(text.data(), text.size());
  csv.Finish();
  TEST_EQUAL(csv.ColumnIndex("stop_name"), 1, ());
  TEST_EQUAL(csv.ColumnIndex("absent"), -1, ());
}

UNIT_TEST(CsvStream_BomBeforeQuotedHeader)
{
  std::string const text =
      "\xEF\xBB\xBF"
      "\"stop_id\",\"stop_name\"\nx,y\n";
  for (size_t chunk : {size_t{1}, text.size()})
  {
    CsvStream csv([](auto const &) {});
    for (size_t i = 0; i < text.size(); i += chunk)
      csv.Feed(text.data() + i, std::min(chunk, text.size() - i));
    csv.Finish();
    TEST_EQUAL(csv.ColumnIndex("stop_id"), 0, (chunk));
    TEST_EQUAL(csv.ColumnIndex("stop_name"), 1, (chunk));
  }
}
}  // namespace csv_stream_tests

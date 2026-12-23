#pragma once

#include "timetable/import_report.hpp"
#include "timetable/timetable.hpp"

#include "coding/zip_reader.hpp"

#include <cstddef>
#include <functional>
#include <string>

namespace timetable
{
class GtfsSource
{
public:
  virtual ~GtfsSource() = default;
  // Sends the contents of |file| ("stops.txt") block by block. false if the file is absent.
  virtual bool Read(std::string const & file, std::function<void(char const *, size_t)> const & onBlock) = 0;
};

// Reads from a zip; finds the files at the root or in a single subfolder.
class ZipGtfsSource : public GtfsSource
{
public:
  explicit ZipGtfsSource(std::string zipPath);
  bool Read(std::string const & file, std::function<void(char const *, size_t)> const & onBlock) override;

private:
  std::string m_zipPath;
  ZipFileReader::FileList m_files;
};

// Leaves |out| untouched unless the status is Ok. Zip errors propagate as ZipFileReader exceptions.
ImportReport ImportGtfs(GtfsSource & source, Timetable & out);
}  // namespace timetable

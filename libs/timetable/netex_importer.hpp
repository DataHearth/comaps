#pragma once

#include "timetable/import_report.hpp"
#include "timetable/timetable.hpp"

#include "coding/zip_reader.hpp"

#include <cstddef>
#include <functional>
#include <string>
#include <vector>

namespace timetable
{
class NetexSource
{
public:
  virtual ~NetexSource() = default;
  virtual std::vector<std::string> XmlFiles() = 0;
  // Sends the contents of |file|, one of XmlFiles(), block by block. An exception thrown by |onBlock| stops the
  // reading and propagates.
  virtual void Read(std::string const & file, std::function<void(char const *, size_t)> const & onBlock) = 0;
};

// Reads from a zip the members named *.xml, whatever the case, in the order of the archive.
class ZipNetexSource : public NetexSource
{
public:
  explicit ZipNetexSource(std::string zipPath);
  std::vector<std::string> XmlFiles() override;
  void Read(std::string const & file, std::function<void(char const *, size_t)> const & onBlock) override;

private:
  std::string m_zipPath;
  ZipFileReader::FileList m_files;
};

// Leaves |out| untouched unless the status is Ok. Zip errors propagate as ZipFileReader exceptions.
ImportReport ImportNetex(NetexSource & source, Timetable & out);
}  // namespace timetable

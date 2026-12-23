project(timetable)

set(SRC
  csv_stream.cpp
  csv_stream.hpp
  date.cpp
  date.hpp
  departures.cpp
  departures.hpp
  gtfs_importer.cpp
  gtfs_importer.hpp
  http_fetcher.cpp
  http_fetcher.hpp
  import_report.cpp
  import_report.hpp
  local_time.cpp
  local_time.hpp
  name_match.cpp
  name_match.hpp
  netex_importer.cpp
  netex_importer.hpp
  network_directory.cpp
  network_directory.hpp
  network_name.cpp
  network_name.hpp
  network_store.cpp
  network_store.hpp
  realtime_feed.cpp
  realtime_feed.hpp
  stop_board.cpp
  stop_board.hpp
  stop_locator.cpp
  stop_locator.hpp
  timetable.cpp
  timetable.hpp
  timetable_builder.cpp
  timetable_builder.hpp
  timetable_serdes.cpp
  timetable_serdes.hpp
  transit_mode.cpp
  transit_mode.hpp
)

omim_add_library(${PROJECT_NAME} ${SRC})

target_link_libraries(${PROJECT_NAME}
  PUBLIC
    base
    coding
    geometry
    platform
  PRIVATE
    cppjansson
)

omim_add_test_subdirectory(timetable_tests)

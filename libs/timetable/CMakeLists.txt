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
  name_match.cpp
  name_match.hpp
  network_directory.cpp
  network_directory.hpp
  network_store.cpp
  network_store.hpp
  stop_locator.cpp
  stop_locator.hpp
  timetable.cpp
  timetable.hpp
  timetable_builder.cpp
  timetable_builder.hpp
  timetable_serdes.cpp
  timetable_serdes.hpp
)

omim_add_library(${PROJECT_NAME} ${SRC})

target_link_libraries(${PROJECT_NAME}
  PUBLIC
    base
    coding
    geometry
  PRIVATE
    cppjansson
    platform
)

omim_add_test_subdirectory(timetable_tests)

project(timetable)

set(SRC
  csv_stream.cpp
  csv_stream.hpp
  date.cpp
  date.hpp
)

omim_add_library(${PROJECT_NAME} ${SRC})

target_link_libraries(${PROJECT_NAME}
  PUBLIC
    base
    coding
    geometry
)

omim_add_test_subdirectory(timetable_tests)

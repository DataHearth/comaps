project(timetable_tests)

set(SRC
  csv_stream_tests.cpp
)

omim_add_test(${PROJECT_NAME} ${SRC})

target_link_libraries(${PROJECT_NAME}
  PUBLIC
    timetable
  PRIVATE
    base
    coding
    geometry
)

project(timetable_tests)

set(SRC
  csv_stream_tests.cpp
  date_tests.cpp
  departures_tests.cpp
  gtfs_importer_tests.cpp
  gtfs_rt_decoder_tests.cpp
  journey_check_tests.cpp
  journey_choice_tests.cpp
  journey_planner_tests.cpp
  journey_search_tests.cpp
  local_time_tests.cpp
  name_match_tests.cpp
  netex_importer_tests.cpp
  network_directory_tests.cpp
  network_name_tests.cpp
  network_store_tests.cpp
  realtime_fetcher_tests.cpp
  realtime_matcher_tests.cpp
  realtime_policy_tests.cpp
  realtime_tests.cpp
  shape_simplifier_tests.cpp
  siri_decoder_tests.cpp
  stop_board_tests.cpp
  stop_links_tests.cpp
  stop_locator_tests.cpp
  timetable_builder_tests.cpp
  timetable_serdes_tests.cpp
  transit_mode_tests.cpp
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

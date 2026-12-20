project(timetable_tool)

set(SRC timetable_tool.cpp)

omim_add_executable(${PROJECT_NAME} ${SRC})

target_link_libraries(${PROJECT_NAME}
  PRIVATE
    base
    coding
    geometry
    i18n
    indexer
    platform
    timetable
)

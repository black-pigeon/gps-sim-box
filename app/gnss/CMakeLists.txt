add_library(gnss-navigation STATIC navigation_values.c sem_reader.c navigation_pages.c multi_nav_backend.c ephemeris.c lnav_stream.c orbit.c rinex_reader.c scene.c symbol_events.c numeric.c wire.c queue.c scene_wire.c ps_stream.c)
target_include_directories(gnss-navigation PUBLIC include)
target_link_libraries(gnss-navigation PUBLIC m)
target_compile_options(gnss-navigation PRIVATE -Wall -Wextra -Werror)

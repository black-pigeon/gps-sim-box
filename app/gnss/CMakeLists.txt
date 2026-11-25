add_library(gnss-navigation STATIC navigation_values.c sem_reader.c navigation_pages.c multi_nav_backend.c)
target_include_directories(gnss-navigation PUBLIC include)
target_link_libraries(gnss-navigation PUBLIC m)
target_compile_options(gnss-navigation PRIVATE -Wall -Wextra -Werror)

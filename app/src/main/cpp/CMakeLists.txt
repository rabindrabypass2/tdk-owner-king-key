cmake_minimum_required(VERSION 3.22.1)
project(tdkgate LANGUAGES CXX)

add_library(tdkgate SHARED
    tdkgate.cpp
)

set_target_properties(tdkgate PROPERTIES
    CXX_STANDARD 17
    CXX_STANDARD_REQUIRED ON
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON
)

target_compile_options(tdkgate PRIVATE
    -O2
    -fPIC
    -fvisibility=hidden
    -ffunction-sections
    -fdata-sections
    -fno-rtti
    -fno-exceptions
    -Wall
)

target_link_options(tdkgate PRIVATE
    -Wl,--gc-sections
    -Wl,--exclude-libs,ALL
    -s
)

find_library(log-lib log)
target_link_libraries(tdkgate ${log-lib})

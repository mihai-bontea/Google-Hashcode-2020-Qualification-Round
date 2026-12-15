cmake_minimum_required(VERSION 3.27)
project(sol1 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

add_executable(sol1 main.cpp
        Data.h
        simulation_state.h
        decision_tree_solver.h
        library_urgency.h
        hill_climber.h)

target_compile_options(sol1 PRIVATE
        -Wall -Wextra
        $<$<CONFIG:Debug>:-Og -g>
        $<$<CONFIG:Release>:-O3 -march=native>
        $<$<CONFIG:RelWithDebInfo>:-O2 -march=native -g>)

target_link_options(sol1 PRIVATE -Wl,--stack,16777216)

find_package(OpenMP REQUIRED)

target_compile_options(sol1 PRIVATE -fopenmp)
target_link_options(sol1 PRIVATE -fopenmp)
target_link_libraries(sol1 PRIVATE OpenMP::OpenMP_CXX)
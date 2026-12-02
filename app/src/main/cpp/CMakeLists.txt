cmake_minimum_required(VERSION 3.22.1)
project("riorisemod")

add_library(riorisemod SHARED native-lib.cpp)

find_library(log-lib log)

target_link_libraries(riorisemod ${log-lib})

cmake_minimum_required(VERSION 3.16.0)
# フレームワーク(ESP-IDF component)を追加する
list(APPEND EXTRA_COMPONENT_DIRS ${CMAKE_CURRENT_LIST_DIR}/../../framework)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(erf_selftest)

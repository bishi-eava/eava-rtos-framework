# eava RTOS Framework for ESP32 - ESP-IDF component
#
# 利用側プロジェクトの CMakeLists.txt で EXTRA_COMPONENT_DIRS にこのディレクトリを追加する。
#   list(APPEND EXTRA_COMPONENT_DIRS <path>/framework)

idf_component_register(
    SRCS
        "src/erf_msg.c"
        "src/erf_task.c"
        "src/erf_timer.c"
        "src/erf_debug.c"
        "port/esp_idf/erf_port.c"
    INCLUDE_DIRS
        "include"
    PRIV_INCLUDE_DIRS
        "src"
        "port/esp_idf"
)

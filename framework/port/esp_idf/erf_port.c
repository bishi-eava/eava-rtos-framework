/**
 * @file    erf_port.c
 * @brief   移植層(ESP-IDF)
 *
 * @date    2026-10-28
 *          Copyright (c) 2026 eava,LLC.
 */

#include "erf_port.h"

// 統計値保護用スピンロック - ヘッダ参照
portMUX_TYPE erf_port_mux = portMUX_INITIALIZER_UNLOCKED;

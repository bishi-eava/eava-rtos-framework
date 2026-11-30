/**
 * @file    erf_port.h
 * @brief   移植層(ESP-IDF)
 * @details ESP-IDFに依存する処理をこのファイルに集める。
 *          ほかの環境へ移植する時はこのディレクトリを差し替える。
 *
 * @date    2026-10-28
 *          Copyright (c) 2026 eava,LLC.
 */
#ifndef __ERF_PORT_H__
#define __ERF_PORT_H__

#include <stdlib.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_idf_version.h"

/** @name ログ */
// @{
#define ERF_LOGE(tag, fmt, ...) ESP_LOGE(tag, fmt, ##__VA_ARGS__)
#define ERF_LOGW(tag, fmt, ...) ESP_LOGW(tag, fmt, ##__VA_ARGS__)
#define ERF_LOGI(tag, fmt, ...) ESP_LOGI(tag, fmt, ##__VA_ARGS__)
#define ERF_LOGD(tag, fmt, ...) ESP_LOGD(tag, fmt, ##__VA_ARGS__)
// @}

/** @name 排他(タスク・ISR共用) */
// @{
/// フレームワーク内部の統計値を保護するスピンロック
extern portMUX_TYPE erf_port_mux;
/// 中でログ出力やメモリ確保をしないこと
#define ERF_PORT_ENTER_CRITICAL() portENTER_CRITICAL_SAFE(&erf_port_mux)
#define ERF_PORT_EXIT_CRITICAL()  portEXIT_CRITICAL_SAFE(&erf_port_mux)
/// 割り込みコンテキストで実行中か
#define ERF_PORT_IN_ISR()         (xPortInIsrContext() != 0)
// @}

/** @name タスク生成 */
// @{
static inline BaseType_t erf_port_task_create(TaskFunction_t func, const char *name, uint32_t stack, void *arg,
                                              UBaseType_t priority, TaskHandle_t *handle, BaseType_t core)
{
    return xTaskCreatePinnedToCore(func, name, stack, arg, priority, handle, core);
}
// @}

/** @name メモリ確保(ESP-IDFや他ライブラリと統一してmallocを使う) */
// @{
/// 0で埋めた領域を確保する。失敗時はNULL
static inline void *erf_port_alloc_zero(size_t size)
{
    void *ptr = malloc(size);
    if (ptr != NULL)
    {
        memset(ptr, 0, size);
    }
    return ptr;
}
#define erf_port_free(ptr) free(ptr)
// @}

/** @name コア・アイドルタスク */
// @{
/// コア数
#define ERF_PORT_CORE_NUM portNUM_PROCESSORS
/// 指定コアのアイドルタスクのハンドル(ESP-IDFの版により関数名が異なる)
#if ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(5, 3, 0)
#define erf_port_get_idle_task(core) xTaskGetIdleTaskHandleForCore(core)
#else
#define erf_port_get_idle_task(core) xTaskGetIdleTaskHandleForCPU(core)
#endif
// @}

/** @name ヒープ情報 */
// @{
#define erf_port_get_free_heap()     esp_get_free_heap_size()
#define erf_port_get_min_free_heap() esp_get_minimum_free_heap_size()
// @}

#endif // __ERF_PORT_H__

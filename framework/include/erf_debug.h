/**
 * @file    erf_debug.h
 * @brief   デバッグ支援
 *
 * @date    2026-10-28
 *          Copyright (c) 2026 eava,LLC.
 */
#ifndef __ERF_DEBUG_H__
#define __ERF_DEBUG_H__

#include "erf_common.h"

#ifdef __cplusplus
extern "C"
{
#endif

/**
 * @brief   タスク状態表示
 * @details 登録タスクごとのステータス・優先度・スタック残量・キュー使用状況・送信失敗回数・破棄数、
 *          ヒープ残量、メッセージ領域の未解放数をシリアルへ出力する。
 *          呼び出し元タスクのコンテキストで出力するため、スタックに余裕のあるタスクから呼ぶこと。
 *
 *          ERF_DEBUG_CPU_USAGE が1で、sdkconfigの CONFIG_FREERTOS_USE_TRACE_FACILITY と
 *          CONFIG_FREERTOS_GENERATE_RUN_TIME_STATS が有効なら、CPU使用率も出力する。
 *          値は前回の呼び出しから今回まで(初回は起動から)の割合で、1コアを100%とする。
 *          前回値を保持するため、CPU使用率を出力する場合は常に同じタスクから呼ぶこと。
 */
void erf_debug_print_tasks(void);

/// タスクの統計値
typedef struct
{
    /// このタスク宛ての送信失敗回数(キュー満杯。タスク・割り込みの両方からの送信を数える)
    uint32_t send_fail_count;
    /// 破棄したメッセージ数(コマンド0、ステータスに合わないコマンドなど)
    uint32_t discard_count;
    /// キュー使用数の最大値
    uint32_t queue_max;
    /// キュー長
    uint32_t queue_len;
} erf_debug_task_stats_t;

/**
 * @brief   タスクの統計値取得
 * @details erf_debug_print_tasks()が出力する値を、アプリから数値として取得する。
 * @param   id : タスクID
 * @param   stats : 格納先
 * @return  ERF_OK : 正常終了
 * @return  ERF_ERR_INVALID_ARG : stats が NULL
 * @return  ERF_ERR_NOT_FOUND : タスクが未登録
 */
erf_err_t erf_debug_get_task_stats(erf_task_id_t id, erf_debug_task_stats_t *stats);

#ifdef __cplusplus
}
#endif
#endif // __ERF_DEBUG_H__

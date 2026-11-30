/**
 * @file    erf_common.h
 * @brief   eava RTOS Framework 共通定義
 * @details エラーコード、タスクIDの型など、フレームワーク全体で使う定義。
 *
 * @date    2026-10-28
 *          Copyright (c) 2026 eava,LLC.
 */
#ifndef __ERF_COMMON_H__
#define __ERF_COMMON_H__

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C"
{
#endif

/** @name 設定値 */
// @{
#ifndef ERF_TASK_MAX
/// 登録できるタスクの最大数(ビルドフラグ -DERF_TASK_MAX=n で変更可)
#define ERF_TASK_MAX 32
#endif

#ifndef ERF_TASK_START_INTERVAL_MS
/// タスク起動の間隔 [ms]。起動集中による電源不足を避けたい基板で設定する(0なら待たない)
#define ERF_TASK_START_INTERVAL_MS 0
#endif

#ifndef ERF_DEBUG_CPU_USAGE
/// erf_debug_print_tasks()でCPU使用率を出力するか(1:する / 0:しない)。ビルドフラグ -DERF_DEBUG_CPU_USAGE=1 で変更可。
/// 1でも、sdkconfigでトレース機能と実行時間統計が無効なら出力しない。
#define ERF_DEBUG_CPU_USAGE 0
#endif
// @}

/** @name エラーコード */
// @{
/// フレームワークのエラーコード
typedef int32_t erf_err_t;

/// 正常終了
#define ERF_OK                  0
/// 異常発生(その他)
#define ERF_FAIL                (-1)
/// 引数異常
#define ERF_ERR_INVALID_ARG     (-2)
/// メモリ確保失敗
#define ERF_ERR_NO_MEM          (-3)
/// 送り先キューが満杯
#define ERF_ERR_QUEUE_FULL      (-4)
/// 送り先タスクが未登録
#define ERF_ERR_NOT_FOUND       (-5)
/// 状態異常(応答不要の要求へ応答した、二重登録など)
#define ERF_ERR_INVALID_STATE   (-6)
// @}

/** @name タスクID */
// @{
/**
 * @brief   タスクID
 * @details 値はアプリ側で enum として一元管理する(例: app_tasks.h)。
 *          0 〜 ERF_TASK_MAX-1 の範囲で付番する。
 */
typedef uint8_t erf_task_id_t;

/// タスクIDなし(ISR、app_main、タイマサービスなどフレームワーク外からの送信)
#define ERF_TASK_NONE 0xFF

#if ERF_TASK_MAX > ERF_TASK_NONE
#error "ERF_TASK_MAX must be 255 or less"
#endif
// @}

#ifdef __cplusplus
}
#endif
#endif // __ERF_COMMON_H__

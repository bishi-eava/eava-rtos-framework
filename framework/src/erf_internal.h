/**
 * @file    erf_internal.h
 * @brief   フレームワーク内部定義
 * @details フレームワークのソース間でのみ共有する。アプリからincludeしないこと。
 *
 * @date    2026-10-28
 *          Copyright (c) 2026 eava,LLC.
 */
#ifndef __ERF_INTERNAL_H__
#define __ERF_INTERNAL_H__

#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "erf_task.h"

/// タスク登録情報
typedef struct
{
    /// タスク定義(NULLなら未登録)
    const erf_task_def_t *def;
    /// 受信メッセージキュー
    QueueHandle_t queue;
    /// タスクハンドル
    TaskHandle_t handle;
    /// このタスク宛ての送信失敗回数
    uint32_t send_fail_count;
    /// キュー使用数の最大値
    UBaseType_t queue_max;
    /// 現在のステータス
    volatile erf_state_t state;
    /// 破棄したメッセージ数(コマンド0、ステータスに合わないコマンドなど)
    uint32_t discard_count;
} erf_task_slot_t;

/**
 * @brief   タスク登録情報取得
 * @return  登録情報。未登録・範囲外ならNULL
 */
erf_task_slot_t *erf_task_get_slot(erf_task_id_t id);

/**
 * @brief   送信結果の記録(ISRからも呼べる)
 * @param   slot : 送り先の登録情報
 * @param   sent : 送信できたか
 * @param   waiting : 送信後のキュー使用数
 */
void erf_task_record_send(erf_task_slot_t *slot, bool sent, UBaseType_t waiting);

/**
 * @brief   メッセージ送信(内部共通・ログなし)
 * @details 送信元・応答コマンドを明示して送る。PTR型の送信失敗時は領域を解放する。
 *          失敗してもログを出さず、送信失敗回数だけを数える。
 *          タイマサービスタスクのようにスタックが小さく、周期的に呼ばれる箇所から使う。
 */
erf_err_t erf_msg_post_quiet(erf_task_id_t to, erf_task_id_t src, uint8_t cmd, uint8_t reply_cmd,
                             erf_msg_type_t type, const void *value, size_t length);

/**
 * @brief   メッセージ送信(内部共通)
 * @details erf_msg_post_quiet()と同じ。失敗時に警告ログ(タグ "erf_msg")を出す。
 */
erf_err_t erf_msg_post(erf_task_id_t to, erf_task_id_t src, uint8_t cmd, uint8_t reply_cmd,
                       erf_msg_type_t type, const void *value, size_t length);

#endif // __ERF_INTERNAL_H__

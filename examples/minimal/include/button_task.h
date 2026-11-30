/**
 * @file    button_task.h
 * @brief   ボタンタスクヘッダ
 *
 * @date    2026-10-28
 *          Copyright (c) 2026 eava,LLC.
 */
#ifndef __BUTTON_TASK_H__
#define __BUTTON_TASK_H__

#include "erf.h"

/**
 * @brief   ボタンタスク コマンド
 * @details ボタンタスクへの指示コマンド
 */
typedef enum
{
    /// 無効(0)
    BUTTON_CMD_NONE = ERF_CMD_NONE,
    /**
     * @brief   サンプリングタイマ満了(自タスク用)
     * @details データ : なし
     */
    BUTTON_CMD_SAMPLE,
    /**
     * @brief   ログ出力完了(ログタスクからの応答)
     * @details データ : U32 x 1 (行番号)
     */
    BUTTON_CMD_LOG_DONE,
} button_cmd_t;

/// ボタンタスク定義
extern const erf_task_def_t button_task_def;

#endif // __BUTTON_TASK_H__

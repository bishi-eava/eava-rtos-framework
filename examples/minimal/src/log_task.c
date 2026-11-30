/**
 * @file    log_task.c
 * @brief   ログ出力タスク
 * @details 他タスクから受け取った文字列に行番号と送信元を付けて出力する。
 *          複数タスクから使われる共用タスクの例として、要求に reply_cmd があれば
 *          行番号を応答する(返信先付きメッセージ)。
 *
 * @date    2026-10-28
 *          Copyright (c) 2026 eava,LLC.
 */

#include <stdio.h>
#include <stdarg.h>

#include "erf.h"
#include "app_tasks.h"
#include "log_task.h"

// プロトタイプ宣言
static void on_message(erf_msg_t *msg);

/** @name ローカル変数 */
// @{
/// 出力済み行数
static uint32_t line_count = 0;
// @}

/// ログタスク定義 - ヘッダ参照
const erf_task_def_t log_task_def =
{
    .id = TASK_ID_LOG,
    .name = "log_task",
    .stack = 3072,
    .priority = 3,
    .core = 1,
    .queue_len = 10,
    .on_init = NULL,
    .on_message = on_message,
};

/** @name ローカル関数 */
// @{
/**
 * @brief   タスク主要処理部
 * @details 受信した領域はこの関数から戻った後にフレームワークが解放する。
 * @param   msg : 他タスクからのコマンドメッセージ
 */
static void on_message(erf_msg_t *msg)
{
    switch (msg->cmd)
    {
        case LOG_CMD_TEXT:
        {
            // 種別と大きさを確かめて取り出す(想定と違えば NULL)
            log_text_t *data = erf_msg_get_data(msg, log_text_t);
            if (data == NULL)
            {
                return;
            }
            data->text[LOG_TEXT_MAX - 1] = '\0';

            const char *src_name = erf_task_get_name(msg->src);
            line_count++;
            printf("[log %lu] %s : %s\n", (unsigned long)line_count, (src_name != NULL) ? src_name : "-", data->text);

            if (msg->reply_cmd != ERF_CMD_NONE)
            {
                erf_msg_reply(msg, ERF_MSG_TYPE_U32, &line_count, sizeof(line_count));
            }
        }
        break;

        default:
            break;
    }
}
// @}

/** @name グローバル関数 */
// @{
// 文字列出力 - ヘッダ参照
erf_err_t log_task_printf(uint8_t reply_cmd, const char *format, ...)
{
    // ポインタ渡し : 確保した領域の所有権は、送信と同時にログタスクへ移る
    log_text_t *data = erf_msg_alloc_data(log_text_t);
    if (data == NULL)
    {
        return ERF_ERR_NO_MEM;
    }
    va_list args;
    va_start(args, format);
    vsnprintf(data->text, sizeof(data->text), format, args);
    va_end(args);
    // 送信に失敗した場合も、領域はフレームワークが解放する。ここから先 data は使わない
    return erf_msg_request_ptr(TASK_ID_LOG, LOG_CMD_TEXT, data, sizeof(log_text_t), reply_cmd);
}
// @}

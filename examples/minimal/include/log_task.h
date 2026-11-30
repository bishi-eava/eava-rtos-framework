/**
 * @file    log_task.h
 * @brief   ログタスクヘッダ
 *
 * @date    2026-10-28
 *          Copyright (c) 2026 eava,LLC.
 */
#ifndef __LOG_TASK_H__
#define __LOG_TASK_H__

#include "erf.h"

/// ログ文字列の最大長(終端含む)
#define LOG_TEXT_MAX 64

/**
 * @brief   ログタスク コマンド
 * @details ログタスクへの指示コマンド
 */
typedef enum
{
    /// 無効(0)
    LOG_CMD_NONE = ERF_CMD_NONE,
    /**
     * @brief   文字列出力
     * @details データ : PTR (log_text_t)
     *          reply_cmd 付きで要求された場合、出力した行番号を U32 x 1 で応答する。
     */
    LOG_CMD_TEXT,
} log_cmd_t;

/// LOG_CMD_TEXT のデータ
typedef struct
{
    /// 出力する文字列
    char text[LOG_TEXT_MAX];
} log_text_t;

/// ログタスク定義
extern const erf_task_def_t log_task_def;

/**
 * @brief   文字列出力
 * @details ログタスクへ LOG_CMD_TEXT を送る(送信ラッパー)。printf()と同じ書式で文字列を作り、ポインタ渡しで送る。
 *          領域の確保から送信までをこの関数の中で行うので、呼び出し側は領域の後始末を考えなくてよい。
 * @param   reply_cmd : 出力した行番号の応答に使うコマンド。応答が不要なら ERF_CMD_NONE
 * @param   format : printf()と同じ書式(LOG_TEXT_MAX を超える分は切り捨てる)
 * @return  ERF_ERR_NO_MEM : 領域を確保できなかった
 * @return  そのほかは erf_msg_request_ptr()と同じ
 */
erf_err_t log_task_printf(uint8_t reply_cmd, const char *format, ...) __attribute__((format(printf, 2, 3)));

#endif // __LOG_TASK_H__

/**
 * @file    isr_source.c
 * @brief   割り込み送信元
 * @details ハードウェアタイマの割り込みから erf_msg_send_from_isr() でメッセージを送る。
 *          割り込み元はコアごとに1つ用意する。
 *
 * @date    2026-11-12
 *          Copyright (c) 2026 eava,LLC.
 */

#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gptimer.h"
#include "esp_timer.h"

#include "erf.h"
#include "isr_test.h"

/** @name グローバル変数 */
// @{
volatile isr_stats_t isr_stats[SOURCE_NUM];
// @}

/** @name ローカル変数 */
// @{
/// 割り込み元のハードウェアタイマ
static gptimer_handle_t isr_timer[SOURCE_NUM];

/// 割り込み側の動作
static volatile isr_mode_t isr_mode[SOURCE_NUM];

/// 割り込み終了時にタスクを切り替えるか
static volatile bool isr_yield[SOURCE_NUM];
// @}

/** @name ローカル関数 */
// @{
/**
 * @brief   送信結果の集計(割り込みコンテキスト)
 */
static void count_result(volatile isr_stats_t *stats, erf_err_t err)
{
    stats->attempts++;
    if (err == ERF_OK)
    {
        stats->ok++;
    }
    else if (err == ERF_ERR_QUEUE_FULL)
    {
        stats->queue_full++;
    }
    else if (err == ERF_ERR_NOT_FOUND)
    {
        stats->not_found++;
    }
    else
    {
        stats->other_errors++;
    }
}

/**
 * @brief   タイマ割り込み処理(割り込みコンテキスト)
 * @details 動作に応じたメッセージを送る。ログ出力や待ちは行わない。
 * @param   user_ctx : 割り込み元の番号
 * @return  true : 割り込み終了時にタスクを切り替える
 */
static bool on_timer_alarm(gptimer_handle_t timer, const gptimer_alarm_event_data_t *edata, void *user_ctx)
{
    int source = (int)(intptr_t)user_ctx;
    volatile isr_stats_t *stats = &isr_stats[source];
    BaseType_t woken = pdFALSE;

    // 想定したコアの割り込みコンテキストで動いていること
    if (xPortGetCoreID() != source || !xPortInIsrContext())
    {
        stats->context_errors++;
    }

    switch (isr_mode[source])
    {
        case ISR_MODE_SEQ:
        {
            uint32_t seq = stats->attempts;
            uint8_t cmd = (source == 0) ? RX_CMD_ISR0_SEQ : RX_CMD_ISR1_SEQ;
            count_result(stats, erf_msg_send_from_isr(TASK_ID_RX, cmd, ERF_MSG_TYPE_U32, &seq, sizeof(seq), &woken));
        }
        break;

        case ISR_MODE_TIME:
        {
            uint32_t now = (uint32_t)esp_timer_get_time();
            count_result(stats, erf_msg_send_from_isr(TASK_ID_RX, RX_CMD_ISR_TIME, ERF_MSG_TYPE_U32, &now, sizeof(now), &woken));
        }
        break;

        case ISR_MODE_TYPES:
        {
            // 1回の割り込みで4種類を続けて送る。woken は使わない(NULL)
            static const uint8_t u8[3] = {0x11, 0x22, 0x33};
            static const uint16_t u16[2] = {0x1234, 0xABCD};
            static const uint32_t u32 = 0xDEADBEEF;
            count_result(stats, erf_msg_send_from_isr(TASK_ID_RX, RX_CMD_ISR_TYPES, ERF_MSG_TYPE_NONE, NULL, 0, NULL));
            count_result(stats, erf_msg_send_from_isr(TASK_ID_RX, RX_CMD_ISR_TYPES, ERF_MSG_TYPE_U8, u8, sizeof(u8), NULL));
            count_result(stats, erf_msg_send_from_isr(TASK_ID_RX, RX_CMD_ISR_TYPES, ERF_MSG_TYPE_U16, u16, sizeof(u16), NULL));
            count_result(stats, erf_msg_send_from_isr(TASK_ID_RX, RX_CMD_ISR_TYPES, ERF_MSG_TYPE_U32, &u32, sizeof(u32), NULL));
        }
        break;

        case ISR_MODE_BAD_ARGS:
        {
            // どれも送られず、エラーが返ること
            uint8_t data[8] = {0};
            stats->bad_ptr = erf_msg_send_from_isr(TASK_ID_RX, RX_CMD_ISR0_SEQ, ERF_MSG_TYPE_PTR, data, sizeof(data), &woken);
            stats->bad_cmd = erf_msg_send_from_isr(TASK_ID_RX, ERF_CMD_NONE, ERF_MSG_TYPE_NONE, NULL, 0, &woken);
            stats->bad_dest = erf_msg_send_from_isr(TASK_ID_NUM, RX_CMD_ISR0_SEQ, ERF_MSG_TYPE_NONE, NULL, 0, &woken);
            stats->bad_range = erf_msg_send_from_isr(ERF_TASK_MAX, RX_CMD_ISR0_SEQ, ERF_MSG_TYPE_NONE, NULL, 0, &woken);
            stats->bad_length = erf_msg_send_from_isr(TASK_ID_RX, RX_CMD_ISR0_SEQ, ERF_MSG_TYPE_U8, data, 5, &woken);
            stats->bad_null = erf_msg_send_from_isr(TASK_ID_RX, RX_CMD_ISR0_SEQ, ERF_MSG_TYPE_U32, NULL, 4, &woken);
            // タスク用の送信関数を割り込みから呼ぶ誤用
            stats->bad_task_api = erf_msg_send(TASK_ID_RX, RX_CMD_ISR0_SEQ, ERF_MSG_TYPE_NONE, NULL, 0);
            stats->attempts++;
        }
        break;

        case ISR_MODE_LATE:
            count_result(stats, erf_msg_send_from_isr(TASK_ID_LATE, LATE_CMD_PING, ERF_MSG_TYPE_NONE, NULL, 0, &woken));
            break;

        default:
            break;
    }
    return isr_yield[source] && (woken == pdTRUE);
}
// @}

/** @name グローバル関数 */
// @{
// 割り込み元の生成 - ヘッダ参照
void isr_source_create(int source)
{
    gptimer_config_t config =
    {
        .clk_src = GPTIMER_CLK_SRC_DEFAULT,
        .direction = GPTIMER_COUNT_UP,
        .resolution_hz = 1000000,
    };
    ESP_ERROR_CHECK(gptimer_new_timer(&config, &isr_timer[source]));
    gptimer_event_callbacks_t callbacks =
    {
        .on_alarm = on_timer_alarm,
    };
    // ここで割り込みが、呼び出したタスクのコアに割り当てられる
    ESP_ERROR_CHECK(gptimer_register_event_callbacks(isr_timer[source], &callbacks, (void *)(intptr_t)source));
    ESP_ERROR_CHECK(gptimer_enable(isr_timer[source]));
}

// 割り込み送信の開始 - ヘッダ参照
void isr_source_start(int source, uint32_t period_us, isr_mode_t mode, bool yield)
{
    memset((void *)&isr_stats[source], 0, sizeof(isr_stats[source]));
    isr_mode[source] = mode;
    isr_yield[source] = yield;

    gptimer_alarm_config_t alarm =
    {
        .alarm_count = period_us,
        .reload_count = 0,
        .flags.auto_reload_on_alarm = true,
    };
    ESP_ERROR_CHECK(gptimer_set_raw_count(isr_timer[source], 0));
    ESP_ERROR_CHECK(gptimer_set_alarm_action(isr_timer[source], &alarm));
    ESP_ERROR_CHECK(gptimer_start(isr_timer[source]));
}

// 割り込み送信の停止 - ヘッダ参照
void isr_source_stop(int source)
{
    ESP_ERROR_CHECK(gptimer_stop(isr_timer[source]));
}
// @}

/**
 * @file    rx_task.c
 * @brief   受信タスク / 後から登録するタスク
 * @details 割り込みと送信タスクから届いたメッセージの、連番の抜け・順序・形式・内容を検査する。
 *
 * @date    2026-11-12
 *          Copyright (c) 2026 eava,LLC.
 */

#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_timer.h"

#include "erf.h"
#include "isr_test.h"

// プロトタイプ宣言
static erf_state_t on_init(void);
static void on_message(erf_msg_t *msg);
static void late_on_message(erf_msg_t *msg);

/** @name グローバル変数 */
// @{
volatile rx_stats_t rx_stats;
volatile uint32_t late_received = 0;
// @}

/** @name ローカル変数 */
// @{
/// 1メッセージあたりの待ち [ms]
static uint8_t delay_ms = 0;
// @}

/// 受信タスク定義 - ヘッダ参照
const erf_task_def_t rx_task_def =
{
    .id = TASK_ID_RX,
    .name = "rx_task",
    .stack = 4096,
    .priority = 10,
    .core = 1,
    .queue_len = 32,
    .on_init = on_init,
    .on_message = on_message,
};

/// 後から登録するタスク定義 - ヘッダ参照
const erf_task_def_t late_task_def =
{
    .id = TASK_ID_LATE,
    .name = "late_task",
    .stack = 3072,
    .priority = 9,
    .core = 1,
    .queue_len = 32,
    .on_message = late_on_message,
};

/** @name ローカル関数 */
// @{
/**
 * @brief   連番の検査
 * @param   stats : 集計先
 * @param   msg : 受信メッセージ
 * @param   src : 想定する送信元
 */
static void check_sequence(volatile seq_stats_t *stats, const erf_msg_t *msg, erf_task_id_t src)
{
    if (msg->src != src || msg->type != ERF_MSG_TYPE_U32 || msg->length != sizeof(uint32_t)
        || msg->reply_cmd != ERF_CMD_NONE)
    {
        stats->format_errors++;
        return;
    }
    uint32_t seq = msg->value.u32;
    if (seq < stats->expected)
    {
        stats->order_errors++;
    }
    else
    {
        stats->gaps += seq - stats->expected;
        stats->expected = seq + 1;
    }
    stats->received++;
}

/**
 * @brief   各種データ型の内容検査
 * @details 割り込み側(ISR_MODE_TYPES)が送る決まった値と一致し、未使用バイトが0であること。
 */
static bool check_types(const erf_msg_t *msg)
{
    if (msg->src != ERF_TASK_NONE || msg->reply_cmd != ERF_CMD_NONE)
    {
        return false;
    }
    switch (msg->type)
    {
        case ERF_MSG_TYPE_NONE:
            return msg->length == 0 && msg->value.u32 == 0;

        case ERF_MSG_TYPE_U8:
            return msg->length == 3 && msg->value.u8[0] == 0x11 && msg->value.u8[1] == 0x22
                   && msg->value.u8[2] == 0x33 && msg->value.u8[3] == 0;

        case ERF_MSG_TYPE_U16:
            return msg->length == 4 && msg->value.u16[0] == 0x1234 && msg->value.u16[1] == 0xABCD;

        case ERF_MSG_TYPE_U32:
            return msg->length == 4 && msg->value.u32 == 0xDEADBEEF;

        default:
            return false;
    }
}

/**
 * @brief   タスク初期化処理
 * @details 割り込み元1を、このタスクと同じコア(コア1)に割り当てる。
 */
static erf_state_t on_init(void)
{
    isr_source_create(1);
    return ERF_STATE_STANDBY;
}

/**
 * @brief   タスク主要処理部
 */
static void on_message(erf_msg_t *msg)
{
    switch (msg->cmd)
    {
        case RX_CMD_ISR0_SEQ:
            check_sequence(&rx_stats.isr[0], msg, ERF_TASK_NONE);
            break;

        case RX_CMD_ISR1_SEQ:
            check_sequence(&rx_stats.isr[1], msg, ERF_TASK_NONE);
            break;

        case RX_CMD_TASK0_SEQ:
            check_sequence(&rx_stats.task[0], msg, TASK_ID_TX0);
            break;

        case RX_CMD_TASK1_SEQ:
            check_sequence(&rx_stats.task[1], msg, TASK_ID_TX1);
            break;

        case RX_CMD_ISR_TIME:
        {
            // 割り込みの中で読んだ時刻から、この処理関数に入るまでの時間
            uint32_t latency = (uint32_t)esp_timer_get_time() - msg->value.u32;
            if (rx_stats.latency_count == 0 || latency < rx_stats.latency_min)
            {
                rx_stats.latency_min = latency;
            }
            if (latency > rx_stats.latency_max)
            {
                rx_stats.latency_max = latency;
            }
            rx_stats.latency_sum += latency;
            rx_stats.latency_count++;
        }
        break;

        case RX_CMD_ISR_TYPES:
            if (check_types(msg))
            {
                rx_stats.types_ok++;
            }
            else
            {
                rx_stats.types_errors++;
            }
            break;

        case RX_CMD_RESET:
            memset((void *)&rx_stats, 0, sizeof(rx_stats));
            break;

        case RX_CMD_SET_DELAY:
            delay_ms = msg->value.u8[0];
            break;

        default:
            break;
    }

    if (delay_ms > 0 && msg->cmd != RX_CMD_SET_DELAY && msg->cmd != RX_CMD_RESET)
    {
        // キュー満杯を起こすための、検証専用の待ち(通常のタスクでは処理関数の中で待たないこと)
        vTaskDelay(pdMS_TO_TICKS(delay_ms));
    }
}

/**
 * @brief   後から登録するタスクの主要処理部
 */
static void late_on_message(erf_msg_t *msg)
{
    if (msg->cmd == LATE_CMD_PING && msg->src == ERF_TASK_NONE && msg->type == ERF_MSG_TYPE_NONE)
    {
        late_received++;
    }
}
// @}

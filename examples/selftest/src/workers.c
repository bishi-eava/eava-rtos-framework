/**
 * @file    workers.c
 * @brief   自己診断 検査対象のタスク
 * @details 折り返し役(echo)、状態遷移テーブルの検査対象(sm)、タイマの検査対象(tmr)。
 *
 * @date    2026-11-12
 *          Copyright (c) 2026 eava,LLC.
 */

#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_timer.h"

#include "erf.h"
#include "selftest.h"

/** @name グローバル変数 */
// @{
volatile echo_record_t echo_record;
volatile sm_record_t sm_record;
volatile tmr_record_t tmr_oneshot, tmr_reload, tmr_short;
// @}

// ============================================================ 折り返し役

/**
 * @brief   折り返し役の主要処理部
 */
static void echo_on_message(erf_msg_t *msg)
{
    switch (msg->cmd)
    {
        case ECHO_CMD_VALUE:
            // 受け取った種別・値・長さのまま応答する
            erf_msg_reply(msg, (erf_msg_type_t)msg->type, msg->value.u8, msg->length);
            break;

        case ECHO_CMD_PTR:
        {
            // 引き取ってから同じ領域で応答する(引き取り後は、フレームワークはこの領域を解放しない)
            size_t length = msg->length;
            uint8_t *data = erf_msg_take(msg);
            if (data != NULL)
            {
                data[0] ^= 0xFF;
                erf_msg_reply_ptr(msg, data, length);
            }
        }
        break;

        case ECHO_CMD_PAUSE:
            vTaskDelay(pdMS_TO_TICKS(msg->value.u32));
            break;

        case ECHO_CMD_RECORD:
            if (echo_record.count < RECORD_MAX)
            {
                echo_record.values[echo_record.count] = msg->value.u32;
            }
            echo_record.count++;
            break;

        case ECHO_CMD_SINK:
            echo_record.sink_count++;
            break;

        case ECHO_CMD_RESET:
            memset((void *)&echo_record, 0, sizeof(echo_record));
            break;

        default:
            break;
    }
}

/// 折り返し役の定義 - ヘッダ参照
const erf_task_def_t echo_task_def =
{
    .id = TASK_ID_ECHO,
    .name = "echo_task",
    .stack = 4096,
    .priority = 6,
    .core = 1,
    .queue_len = 8,
    .on_message = echo_on_message,
};

// ============================================================ 状態遷移テーブルの検査対象

/**
 * @brief   呼ばれた処理関数の記録
 */
static void sm_note(uint8_t handler)
{
    if (sm_record.count < RECORD_MAX)
    {
        sm_record.handlers[sm_record.count] = handler;
    }
    sm_record.count++;
}

static erf_state_t sm_go_a(erf_msg_t *msg)       { sm_note(1); return SM_STATE_A; }
static erf_state_t sm_keep(erf_msg_t *msg)       { sm_note(2); return ERF_STATE_KEEP; }
static erf_state_t sm_go_b(erf_msg_t *msg)       { sm_note(3); return SM_STATE_B; }
static erf_state_t sm_bad_state(erf_msg_t *msg)  { sm_note(4); return 200; }
static erf_state_t sm_zero_state(erf_msg_t *msg) { sm_note(5); return ERF_STATE_INVALID; }
static erf_state_t sm_keep_in_b(erf_msg_t *msg)  { sm_note(7); return ERF_STATE_KEEP; }
static erf_state_t sm_back(erf_msg_t *msg)       { sm_note(8); return SM_STATE_STANDBY; }

static erf_state_t sm_ptr(erf_msg_t *msg)
{
    sm_note(6);
    if (msg->type == ERF_MSG_TYPE_PTR && msg->length > 0)
    {
        sm_record.ptr_first_byte = ((uint8_t *)msg->value.p)[0];
    }
    return ERF_STATE_KEEP;
}

/**
 * @brief   状態遷移テーブル(5ステータス x 8コマンド。行数と列数を変えて、添字の取り違えを見つけられるようにする)
 */
static const erf_state_handler_t sm_state_table[SM_STATE_NUM][SM_CMD_NUM] =
{
    /*                        NONE  GO_A     GO_B     KEEP          BAD_STATE     ZERO_STATE     PTR     BACK    */
    [SM_STATE_INVALID] = {    NULL, NULL,    NULL,    NULL,         NULL,         NULL,          NULL,   NULL    },
    [SM_STATE_INIT]    = {    NULL, NULL,    NULL,    NULL,         NULL,         NULL,          NULL,   NULL    },
    [SM_STATE_STANDBY] = {    NULL, sm_go_a, NULL,    sm_keep,      NULL,         NULL,          NULL,   NULL    },
    [SM_STATE_A]       = {    NULL, NULL,    sm_go_b, sm_keep,      sm_bad_state, sm_zero_state, sm_ptr, sm_back },
    [SM_STATE_B]       = {    NULL, NULL,    NULL,    sm_keep_in_b, NULL,         NULL,          NULL,   sm_back },
};

/// 状態遷移テーブルの検査対象の定義 - ヘッダ参照(on_init を指定しないので、最初のステータスは待機になる)
const erf_task_def_t sm_task_def =
{
    .id = TASK_ID_SM,
    .name = "sm_task",
    .stack = 4096,
    .priority = 6,
    .core = 1,
    .queue_len = 8,
    ERF_STATE_TABLE(sm_state_table),
};

// ============================================================ タイマの検査対象

/// 1回のみ 50ms / 周期 10ms / 1回のみ 20ms
static erf_timer_t oneshot_timer = NULL;
static erf_timer_t reload_timer = NULL;
static erf_timer_t short_timer = NULL;

/// 各タイマを最後に開始した時刻 [us]
static int64_t oneshot_start_us = 0;
static int64_t short_start_us = 0;

/**
 * @brief   満了の記録
 * @param   record : 記録先
 * @param   timer : 満了したタイマ
 * @param   msg : 満了メッセージ
 * @param   start_us : 最後に開始した時刻
 */
static void tmr_note(volatile tmr_record_t *record, erf_timer_t timer, const erf_msg_t *msg, int64_t start_us)
{
    if (erf_timer_is_current(timer, msg))
    {
        record->current++;
        record->elapsed_ms = (uint32_t)((esp_timer_get_time() - start_us) / 1000);
        record->retry_count = erf_timer_get_retry_count(timer);
    }
    else
    {
        record->stale++;
    }
}

/**
 * @brief   タイマの検査対象の初期化
 */
static erf_state_t tmr_on_init(void)
{
    oneshot_timer = erf_timer_create(TASK_ID_TMR, TMR_CMD_ONESHOT_FIRE, 50, false);
    reload_timer = erf_timer_create(TASK_ID_TMR, TMR_CMD_RELOAD_FIRE, 10, true);
    short_timer = erf_timer_create(TASK_ID_TMR, TMR_CMD_SHORT_FIRE, 20, false);
    if (oneshot_timer == NULL || reload_timer == NULL || short_timer == NULL)
    {
        return ERF_STATE_INIT;
    }
    return ERF_STATE_STANDBY;
}

/**
 * @brief   タイマの検査対象の主要処理部
 */
static void tmr_on_message(erf_msg_t *msg)
{
    switch (msg->cmd)
    {
        case TMR_CMD_ONESHOT_FIRE:
            tmr_note(&tmr_oneshot, oneshot_timer, msg, oneshot_start_us);
            break;

        case TMR_CMD_RELOAD_FIRE:
            tmr_note(&tmr_reload, reload_timer, msg, 0);
            break;

        case TMR_CMD_SHORT_FIRE:
            tmr_note(&tmr_short, short_timer, msg, short_start_us);
            break;

        case TMR_CMD_RUN_ONESHOT:
            oneshot_start_us = esp_timer_get_time();
            erf_timer_start(oneshot_timer);
            break;

        case TMR_CMD_RUN_RELOAD:
            erf_timer_start(reload_timer);
            break;

        case TMR_CMD_STOP_RELOAD:
            erf_timer_stop(reload_timer);
            break;

        case TMR_CMD_RUN_SHORT:
            short_start_us = esp_timer_get_time();
            erf_timer_start(short_timer);
            break;

        case TMR_CMD_STALE:
            // 開始 → 処理を止めている間に満了がキューへ入る → 止めて開始し直す。
            // この後、古い満了(無視されるべき)と、開始し直した分の満了が順に届く
            erf_timer_start(short_timer);
            vTaskDelay(pdMS_TO_TICKS(40));
            erf_timer_stop(short_timer);
            short_start_us = esp_timer_get_time();
            erf_timer_start(short_timer);
            break;

        case TMR_CMD_BLOCK:
            vTaskDelay(pdMS_TO_TICKS(msg->value.u32));
            break;

        case TMR_CMD_RESET:
            memset((void *)&tmr_oneshot, 0, sizeof(tmr_oneshot));
            memset((void *)&tmr_reload, 0, sizeof(tmr_reload));
            memset((void *)&tmr_short, 0, sizeof(tmr_short));
            break;

        default:
            break;
    }
}

/// タイマの検査対象の定義 - ヘッダ参照(満杯を作りやすいよう、キューを短くしている)
const erf_task_def_t tmr_task_def =
{
    .id = TASK_ID_TMR,
    .name = "tmr_task",
    .stack = 4096,
    .priority = 6,
    .core = 1,
    .queue_len = 4,
    .on_init = tmr_on_init,
    .on_message = tmr_on_message,
};

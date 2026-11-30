/**
 * @file    tx_task.c
 * @brief   送信タスク(2個)
 * @details 割り込みと同時に、タスクコンテキストから受信タスクの同じキューへ送り続ける。
 *          送信タスク0はコア0、送信タスク1は受信タスク・割り込み元1と同じコア1で動く。
 *          1msごとに複数個を、ばらばらな間隔で送る(割り込みとの重なり方を毎回変えるため)。
 *
 * @date    2026-11-12
 *          Copyright (c) 2026 eava,LLC.
 */

#include <string.h>
#include "esp_rom_sys.h"

#include "erf.h"
#include "isr_test.h"

/// 送信の間に入れる待ちの最大 [us]
#define TX_GAP_MAX_US 48

// プロトタイプ宣言
static erf_state_t on_init(void);
static void on_message(erf_msg_t *msg);

/** @name グローバル変数 */
// @{
volatile tx_stats_t tx_stats[SOURCE_NUM];
// @}

/** @name ローカル変数 */
// @{
/// 送信周期タイマ
static erf_timer_t tick_timer[SOURCE_NUM];

/// 待ち時間を決める乱数の状態
static uint32_t random_state[SOURCE_NUM] = {0x12345678, 0x9ABCDEF1};
// @}

/// 送信タスク0定義 - ヘッダ参照
const erf_task_def_t tx0_task_def =
{
    .id = TASK_ID_TX0,
    .name = "tx0_task",
    .stack = 4096,
    .priority = 8,
    .core = 0,
    .queue_len = 16,
    .on_init = on_init,
    .on_message = on_message,
};

/// 送信タスク1定義 - ヘッダ参照
const erf_task_def_t tx1_task_def =
{
    .id = TASK_ID_TX1,
    .name = "tx1_task",
    .stack = 4096,
    .priority = 8,
    .core = 1,
    .queue_len = 16,
    .on_init = on_init,
    .on_message = on_message,
};

/** @name ローカル関数 */
// @{
/**
 * @brief   自タスクの番号取得
 * @return  送信タスク0なら0、送信タスク1なら1
 */
static int self_index(void)
{
    return (erf_task_self() == TASK_ID_TX1) ? 1 : 0;
}

/**
 * @brief   乱数(xorshift)
 */
static uint32_t next_random(int index)
{
    uint32_t x = random_state[index];
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    random_state[index] = x;
    return x;
}

/**
 * @brief   タスク初期化処理
 * @details 送信タスク0は、割り込み元0を自分のコア(コア0)に割り当てる。
 */
static erf_state_t on_init(void)
{
    int index = self_index();
    if (index == 0)
    {
        isr_source_create(0);
    }
    tick_timer[index] = erf_timer_create(erf_task_self(), TX_CMD_TICK, TX_INTERVAL_MS, true);
    return ERF_STATE_STANDBY;
}

/**
 * @brief   タスク主要処理部
 */
static void on_message(erf_msg_t *msg)
{
    int index = self_index();
    volatile tx_stats_t *stats = &tx_stats[index];

    switch (msg->cmd)
    {
        case TX_CMD_START:
            memset((void *)stats, 0, sizeof(*stats));
            erf_timer_start(tick_timer[index]);
            break;

        case TX_CMD_STOP:
            erf_timer_stop(tick_timer[index]);
            break;

        case TX_CMD_TICK:
            for (int i = 0; i < TX_BURST; i++)
            {
                uint32_t seq = stats->attempts;
                uint8_t cmd = (index == 0) ? RX_CMD_TASK0_SEQ : RX_CMD_TASK1_SEQ;
                erf_err_t err = erf_msg_send(TASK_ID_RX, cmd, ERF_MSG_TYPE_U32, &seq, sizeof(seq));
                stats->attempts++;
                if (err == ERF_OK)
                {
                    stats->ok++;
                }
                else if (err == ERF_ERR_QUEUE_FULL)
                {
                    stats->queue_full++;
                }
                else
                {
                    stats->other_errors++;
                }
                // 検証専用の待ち(CPUを使ったまま待つ)
                esp_rom_delay_us(next_random(index) % TX_GAP_MAX_US);
            }
            break;

        default:
            break;
    }
}
// @}

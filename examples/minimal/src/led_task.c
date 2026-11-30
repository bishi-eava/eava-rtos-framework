/**
 * @file    led_task.c
 * @brief   LED制御タスク
 * @details 点灯・消灯・点滅の指示でLEDを制御する。状態遷移テーブル方式の例。
 *          現在のステータスに合わないコマンド(点灯中の点灯指示など)はフレームワークが破棄する。
 *          点滅も自タスク宛タイマのメッセージで処理し、点滅中以外に届いた満了は破棄される。
 *
 * @date    2026-10-28
 *          Copyright (c) 2026 eava,LLC.
 */

#include "esp_log.h"
#include "driver/gpio.h"

#include "erf.h"
#include "app_tasks.h"
#include "led_task.h"

#ifndef LED_GPIO
/// LED出力ピン(ESP32-DevKitCの多くはGPIO2にLEDがある)。ボードごとにビルドフラグ -DLED_GPIO=... で変更する
#define LED_GPIO GPIO_NUM_2
#endif
/// 点滅周期の半分 [ms]
#define LED_BLINK_INTERVAL_MS 250

// プロトタイプ宣言
static erf_state_t on_init(void);
static erf_state_t turn_on(erf_msg_t *msg);
static erf_state_t turn_off(erf_msg_t *msg);
static erf_state_t start_blink(erf_msg_t *msg);
static erf_state_t toggle_blink(erf_msg_t *msg);

/** @name ローカル変数 */
// @{
/// ログ表示タグ
static const char *logtag = "led_task";

/// 点滅タイマ
static erf_timer_t blink_timer = NULL;

/// 現在の出力レベル
static uint32_t current_level = 0;

/**
 * @brief   状態遷移テーブル
 * @details [ステータス][コマンド] の処理関数。NULLの組み合わせは破棄される。
 */
static const erf_state_handler_t led_state_table[LED_STATE_NUM][LED_CMD_NUM] =
{
    /*                         NONE  ON       OFF       BLINK        BLINK_TICK   */
    [LED_STATE_INVALID] = {    NULL, NULL,    NULL,     NULL,        NULL         },
    [LED_STATE_INIT]    = {    NULL, NULL,    NULL,     NULL,        NULL         },
    [LED_STATE_STANDBY] = {    NULL, turn_on, NULL,     start_blink, NULL         },
    [LED_STATE_ON]      = {    NULL, NULL,    turn_off, start_blink, NULL         },
    [LED_STATE_BLINK]   = {    NULL, turn_on, turn_off, NULL,        toggle_blink },
};
// @}

/// LEDタスク定義 - ヘッダ参照
const erf_task_def_t led_task_def =
{
    .id = TASK_ID_LED,
    .name = "led_task",
    .stack = 3072,
    .priority = 5,
    .core = 1,
    .queue_len = 10,
    .on_init = on_init,
    ERF_STATE_TABLE(led_state_table),
};

/** @name ローカル関数 */
// @{
/**
 * @brief   出力レベル設定
 */
static void set_level(uint32_t level)
{
    current_level = level;
    gpio_set_level(LED_GPIO, level);
}

/**
 * @brief   タスク初期化処理
 * @return  最初のステータス(待機)
 */
static erf_state_t on_init(void)
{
    gpio_reset_pin(LED_GPIO);
    set_level(0);
    gpio_set_direction(LED_GPIO, GPIO_MODE_OUTPUT);

    blink_timer = erf_timer_create(TASK_ID_LED, LED_CMD_BLINK_TICK, LED_BLINK_INTERVAL_MS, true);
    if (blink_timer == NULL)
    {
        // 初期化中のまま残す。タスク状態表示の state が 1 (INIT) になるので異常に気づける
        ESP_LOGE(logtag, "timer create error");
        return LED_STATE_INIT;
    }
    return LED_STATE_STANDBY;
}

/**
 * @brief   点灯
 * @return  点灯中
 */
static erf_state_t turn_on(erf_msg_t *msg)
{
    erf_timer_stop(blink_timer);
    set_level(1);
    ESP_LOGI(logtag, "on");
    return LED_STATE_ON;
}

/**
 * @brief   消灯
 * @return  待機(消灯中)
 */
static erf_state_t turn_off(erf_msg_t *msg)
{
    erf_timer_stop(blink_timer);
    set_level(0);
    ESP_LOGI(logtag, "off");
    return LED_STATE_STANDBY;
}

/**
 * @brief   点滅開始
 * @return  点滅中
 */
static erf_state_t start_blink(erf_msg_t *msg)
{
    set_level(1);
    erf_timer_start(blink_timer);
    ESP_LOGI(logtag, "blink");
    return LED_STATE_BLINK;
}

/**
 * @brief   点滅反転
 * @return  遷移しない
 */
static erf_state_t toggle_blink(erf_msg_t *msg)
{
    // 点滅タイマの、いま動いている分の満了だけを受け付ける。
    // 止める前の古い満了や、他タスクが誤って送ってきた同じコマンドは無視する
    if (erf_timer_is_current(blink_timer, msg))
    {
        set_level(!current_level);
    }
    return ERF_STATE_KEEP;
}
// @}

/** @name グローバル関数 */
// @{
// 点灯 - ヘッダ参照
erf_err_t led_task_turn_on(void)
{
    return erf_msg_send(TASK_ID_LED, LED_CMD_ON, ERF_MSG_TYPE_NONE, NULL, 0);
}

// 消灯 - ヘッダ参照
erf_err_t led_task_turn_off(void)
{
    return erf_msg_send(TASK_ID_LED, LED_CMD_OFF, ERF_MSG_TYPE_NONE, NULL, 0);
}

// 点滅 - ヘッダ参照
erf_err_t led_task_blink(void)
{
    return erf_msg_send(TASK_ID_LED, LED_CMD_BLINK, ERF_MSG_TYPE_NONE, NULL, 0);
}
// @}

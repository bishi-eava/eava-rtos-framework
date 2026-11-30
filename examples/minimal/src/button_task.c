/**
 * @file    button_task.c
 * @brief   ボタン入力タスク
 * @details 自タスク宛タイマで周期的にボタンを読み、押されるたびに
 *          LEDの点灯モードを 消灯 → 点灯 → 点滅 → 消灯 … と切り替える。
 *          あわせてログタスクへ文字列を送り(ポインタ渡し)、出力した行番号の応答を受け取る。
 *          長押しすると同じ指示をもう一度送る。LEDタスクのステータスに合わないコマンドとなり、
 *          フレームワークに破棄される(破棄の動作確認用)。
 *
 * @date    2026-10-28
 *          Copyright (c) 2026 eava,LLC.
 */

#include "esp_log.h"
#include "driver/gpio.h"

#include "erf.h"
#include "app_tasks.h"
#include "button_task.h"
#include "led_task.h"
#include "log_task.h"

#ifndef BUTTON_GPIO
/// ボタン入力ピン(ESP32-DevKitCのBOOTボタン、押下でLow)。ボードごとにビルドフラグ -DBUTTON_GPIO=... で変更する
#define BUTTON_GPIO GPIO_NUM_0
#endif
/// サンプリング周期 [ms]
#define BUTTON_SAMPLE_INTERVAL_MS 20
/// 確定に必要な連続一致回数(チャタリング除去)
#define BUTTON_STABLE_COUNT 2
/// 長押しと判定する時間 [ms]
#define BUTTON_LONG_PRESS_MS 1000
/// 長押しと判定するサンプリング回数
#define BUTTON_LONG_PRESS_COUNT (BUTTON_LONG_PRESS_MS / BUTTON_SAMPLE_INTERVAL_MS)

/// LEDへの指示の順番
typedef enum
{
    /// 消灯
    LED_REQUEST_OFF = 0,
    /// 点灯
    LED_REQUEST_ON,
    /// 点滅
    LED_REQUEST_BLINK,
    /// 指示数
    LED_REQUEST_NUM
} led_request_t;

// プロトタイプ宣言
static erf_state_t on_init(void);
static void on_message(erf_msg_t *msg);

/** @name ローカル変数 */
// @{
/// ログ表示タグ
static const char *logtag = "button_task";

/// サンプリングタイマ
static erf_timer_t sample_timer = NULL;

/// 確定済み入力レベル
static int stable_level = 1;

/// 確定済みと異なる入力の連続回数
static uint8_t change_count = 0;

/// 押下が続いているサンプリング回数(長押し判定後は加算しない)
static uint32_t hold_count = 0;

/// 押下回数
static uint32_t press_count = 0;

/// 最後に送ったLEDへの指示
static led_request_t led_request = LED_REQUEST_OFF;
// @}

/// ボタンタスク定義 - ヘッダ参照
const erf_task_def_t button_task_def =
{
    .id = TASK_ID_BUTTON,
    .name = "button_task",
    .stack = 3072,
    .priority = 6,
    .core = 1,
    .queue_len = 10,
    .on_init = on_init,
    .on_message = on_message,
};

/** @name ローカル関数 */
// @{
/**
 * @brief   LEDへの指示送信
 * @details 送信ラッパー経由でLEDタスクへコマンドを送る。
 * @param   request : 送る指示
 * @return  送信ラッパーの戻り値
 */
static erf_err_t send_led_request(led_request_t request)
{
    switch (request)
    {
        case LED_REQUEST_ON:
            return led_task_turn_on();

        case LED_REQUEST_BLINK:
            return led_task_blink();

        default:
            return led_task_turn_off();
    }
}

/**
 * @brief   押下時処理
 * @details LEDへ 消灯 → 点灯 → 点滅 → 消灯 … の順に指示を送り、ログを送る。
 */
static void on_press(void)
{
    press_count++;
    led_request_t next = (led_request_t)((led_request + 1) % LED_REQUEST_NUM);
    // 送れたときだけ次へ進める(送れなかったのに進めると、LEDの実際の状態とずれてしまう)
    if (send_led_request(next) != ERF_OK)
    {
        ESP_LOGW(logtag, "led request failed");
        return;
    }
    led_request = next;
    // ログは届かなくても動作に影響しないので、戻り値は見ない
    log_task_printf(BUTTON_CMD_LOG_DONE, "button pressed : count=%lu led_request=%d",
                    (unsigned long)press_count, (int)led_request);
}

/**
 * @brief   長押し時処理
 * @details 押下時と同じ指示をもう一度送る。LEDタスクはすでにその指示のステータスにいるので、
 *          状態遷移テーブルがNULLの組み合わせとなり破棄される(LEDタスクのdiscardが1増える)。
 */
static void on_long_press(void)
{
    send_led_request(led_request);
    log_task_printf(BUTTON_CMD_LOG_DONE, "long press (resend) : count=%lu led_request=%d",
                    (unsigned long)press_count, (int)led_request);
}

/**
 * @brief   サンプリング
 * @details 確定済みと異なる入力が規定回数続いたら確定し、押下(High→Low)なら押下時処理を行う。
 */
static void sample(void)
{
    int level = gpio_get_level(BUTTON_GPIO);
    if (level == stable_level)
    {
        change_count = 0;
        // 押下が続いていれば長押しを判定する(1回の押下につき1度だけ)
        if (stable_level == 0 && hold_count < BUTTON_LONG_PRESS_COUNT)
        {
            if (++hold_count == BUTTON_LONG_PRESS_COUNT)
            {
                on_long_press();
            }
        }
        return;
    }
    if (++change_count < BUTTON_STABLE_COUNT)
    {
        return;
    }
    change_count = 0;
    stable_level = level;
    hold_count = 0;
    if (level == 0)
    {
        on_press();
    }
}

/**
 * @brief   タスク初期化処理
 * @return  最初のステータス(ステータスを持たないタスクなので待機)
 */
static erf_state_t on_init(void)
{
    gpio_reset_pin(BUTTON_GPIO);
    gpio_set_direction(BUTTON_GPIO, GPIO_MODE_INPUT);
    gpio_set_pull_mode(BUTTON_GPIO, GPIO_PULLUP_ONLY);
    stable_level = gpio_get_level(BUTTON_GPIO);
    if (stable_level == 0)
    {
        // 押されたまま起動した場合は、長押しとして扱わない
        hold_count = BUTTON_LONG_PRESS_COUNT;
    }

    sample_timer = erf_timer_create(TASK_ID_BUTTON, BUTTON_CMD_SAMPLE, BUTTON_SAMPLE_INTERVAL_MS, true);
    if (sample_timer == NULL || erf_timer_start(sample_timer) != ERF_OK)
    {
        // 初期化中のまま残す。タスク状態表示の state が 1 (INIT) になるので異常に気づける
        ESP_LOGE(logtag, "timer error");
        return ERF_STATE_INIT;
    }
    return ERF_STATE_STANDBY;
}

/**
 * @brief   タスク主要処理部
 * @param   msg : 他タスクからのコマンドメッセージ
 */
static void on_message(erf_msg_t *msg)
{
    switch (msg->cmd)
    {
        case BUTTON_CMD_SAMPLE:
            // 自タスクのタイマからの満了だけを受け付ける
            if (erf_timer_is_current(sample_timer, msg))
            {
                sample();
            }
            break;

        case BUTTON_CMD_LOG_DONE:
            // 送信元と、データの種別・長さを確かめてから使う
            if (msg->src != TASK_ID_LOG || !erf_msg_check(msg, ERF_MSG_TYPE_U32, sizeof(uint32_t)))
            {
                return;
            }
            ESP_LOGI(logtag, "log line %lu written", (unsigned long)msg->value.u32);
            break;

        default:
            break;
    }
}
// @}

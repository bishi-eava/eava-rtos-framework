/**
 * @file    led_task.h
 * @brief   LEDタスクヘッダ
 *
 * @date    2026-10-28
 *          Copyright (c) 2026 eava,LLC.
 */
#ifndef __LED_TASK_H__
#define __LED_TASK_H__

#include "erf.h"

/**
 * @brief   LEDタスク コマンド
 * @details LEDタスクへの指示コマンド。データはいずれもなし。
 */
typedef enum
{
    /// 無効(0)
    LED_CMD_NONE = ERF_CMD_NONE,
    /// 点灯
    LED_CMD_ON,
    /// 消灯
    LED_CMD_OFF,
    /// 点滅
    LED_CMD_BLINK,
    /// 点滅タイマ満了(自タスク用)
    LED_CMD_BLINK_TICK,
    /// コマンド数
    LED_CMD_NUM
} led_cmd_t;

/**
 * @brief   LEDタスク ステータス
 * @details 他タスクから参照する場合は erf_task_get_state(TASK_ID_LED) の値をこの定義で解釈する。
 */
typedef enum
{
    /// 無効(0)
    LED_STATE_INVALID = ERF_STATE_INVALID,
    /// 初期化中
    LED_STATE_INIT = ERF_STATE_INIT,
    /// 待機(消灯中)
    LED_STATE_STANDBY = ERF_STATE_STANDBY,
    /// 点灯中
    LED_STATE_ON = ERF_STATE_USER,
    /// 点滅中
    LED_STATE_BLINK,
    /// ステータス数
    LED_STATE_NUM
} led_state_t;

/// LEDタスク定義
extern const erf_task_def_t led_task_def;

/**
 * @brief   点灯
 * @details LEDタスクへ LED_CMD_ON を送る(送信ラッパー)。点灯中に送った場合は破棄される。
 * @return  erf_msg_send()と同じ
 */
erf_err_t led_task_turn_on(void);

/**
 * @brief   消灯
 * @details LEDタスクへ LED_CMD_OFF を送る(送信ラッパー)。消灯中に送った場合は破棄される。
 * @return  erf_msg_send()と同じ
 */
erf_err_t led_task_turn_off(void);

/**
 * @brief   点滅
 * @details LEDタスクへ LED_CMD_BLINK を送る(送信ラッパー)。点滅中に送った場合は破棄される。
 * @return  erf_msg_send()と同じ
 */
erf_err_t led_task_blink(void);

#endif // __LED_TASK_H__

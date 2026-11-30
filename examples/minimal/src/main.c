/**
 * @file    main.c
 * @brief   メイン処理
 * @details 全タスクを起動し、以後は定期的にタスク状態を表示する。
 *
 * @date    2026-10-28
 *          Copyright (c) 2026 eava,LLC.
 */

#include <stdio.h>
#include <stdlib.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"

#include "erf.h"
#include "app_tasks.h"
#include "button_task.h"
#include "led_task.h"
#include "log_task.h"

/// タスク状態表示の周期 [ms]
#define STATUS_INTERVAL_MS 10000

/// ログ表示タグ
static const char *logtag = "app_main";

/// タスク登録テーブル(起動モードごとに別テーブルを用意してもよい)
static const erf_task_def_t *const app_tasks[] =
{
    &led_task_def,
    &button_task_def,
    &log_task_def,
};

/**
 * @brief   メイン関数
 * @details 電源投入時、FreeRTOSによる初期化完了後に最初に呼ばれる。
 */
void app_main(void)
{
    ESP_LOGI(logtag, "Boot up the erf minimal example ...");

    // ----- タスク生成・起動
    erf_err_t err = erf_task_start_all(app_tasks, sizeof(app_tasks) / sizeof(app_tasks[0]));
    if (err != ERF_OK)
    {
        ESP_LOGE(logtag, "task start failed : err=%d", (int)err);
        abort();
    }

    // 起動メッセージ(フレームワーク外からの送信なので src は ERF_TASK_NONE、応答なし)
    log_task_printf(ERF_CMD_NONE, "started. press the button (hold 1s : resend).");

    // タスクループ
    while (true)
    {
        vTaskDelay(pdMS_TO_TICKS(STATUS_INTERVAL_MS));
        erf_debug_print_tasks();
    }
}

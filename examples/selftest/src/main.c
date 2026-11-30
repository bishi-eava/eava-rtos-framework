/**
 * @file    main.c
 * @brief   eava RTOS Framework for ESP32 自己診断
 * @details タスクを起動する。検証は進行役のタスク(driver.c)が順に実行する。
 *
 * @date    2026-11-12
 *          Copyright (c) 2026 eava,LLC.
 */

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"

#include "erf.h"
#include "selftest.h"

/// ログ表示タグ
static const char *logtag = "selftest";

/// タスク登録テーブル
static const erf_task_def_t *const app_tasks[] =
{
    &driver_task_def,
    &echo_task_def,
    &sm_task_def,
    &tmr_task_def,
};

erf_err_t main_request_result = ERF_OK;
erf_err_t main_request_ptr_result = ERF_OK;

/**
 * @brief   メイン関数
 */
void app_main(void)
{
    ESP_LOGI(logtag, "Boot up the erf selftest ...");
    // わざと失敗させる検証が多いので、フレームワークの警告・エラーログは止める
    esp_log_level_set("erf_msg", ESP_LOG_NONE);
    esp_log_level_set("erf_task", ESP_LOG_NONE);

    if (erf_task_start_all(app_tasks, sizeof(app_tasks) / sizeof(app_tasks[0])) != ERF_OK)
    {
        ESP_LOGE(logtag, "task start failed");
        abort();
    }

    // フレームワーク外のタスク(app_main)から応答付きで要求すると、送らずにエラーが返ること。
    // 結果は進行役が判定する(進行役は起動直後に少し待つので、その間にここが実行される)
    main_request_result = erf_msg_request(TASK_ID_ECHO, ECHO_CMD_VALUE, ERF_MSG_TYPE_NONE, NULL, 0, DRIVER_CMD_REPLY);
    void *data = erf_msg_alloc(8);
    main_request_ptr_result = (data != NULL)
                              ? erf_msg_request_ptr(TASK_ID_ECHO, ECHO_CMD_SINK, data, 8, DRIVER_CMD_REPLY)
                              : ERF_ERR_NO_MEM;

    while (true)
    {
        vTaskDelay(pdMS_TO_TICKS(10000));
    }
}

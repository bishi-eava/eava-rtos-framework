/**
 * @file    erf_timer.c
 * @brief   自タスク宛タイマ
 * @details タイマのコールバックでは処理を行わず、指定タスクへコマンドを送るだけにする。
 *
 * @date    2026-10-28
 *          Copyright (c) 2026 eava,LLC.
 */

#include "freertos/FreeRTOS.h"
#include "freertos/timers.h"

#include "erf_port.h"
#include "erf_timer.h"
#include "erf_internal.h"

/// 1回のみのタイマで満了を送れなかった(キュー満杯)ときの、再送までの時間 [ms]
#define RETRY_INTERVAL_MS 10

/// タイマ管理情報
struct erf_timer
{
    /// FreeRTOSのタイマ
    TimerHandle_t handle;
    /// 送り先タスク
    erf_task_id_t owner;
    /// 満了時に送るコマンド
    uint8_t cmd;
    /// 周期動作か
    bool reload;
    /// 動作中か(開始でtrue、停止でfalse)
    bool running;
    /// 周期 [tick]
    TickType_t period;
    /// 開始番号。開始・停止のたびに1進める。満了メッセージに入れて送り、古い満了の判定に使う
    uint32_t generation;
    /// 最後に開始した時刻 [tick]
    TickType_t start_tick;
    /// 満了を送れなかった回数(送れるまで数え続ける。開始・停止、送信成功で0に戻す)
    uint32_t fail_pending;
    /// 直近に送った満了について、その前に送れなかった回数
    uint32_t retry_count;
};

/** @name ローカル関数 */
// @{
/**
 * @brief   タイマ満了コールバック
 * @details タイマサービスタスク上で呼ばれるため、ここでは送信以外の処理をしない。
 * @param   handle : 満了したタイマ
 */
static void timer_callback(TimerHandle_t handle)
{
    struct erf_timer *timer = (struct erf_timer *)pvTimerGetTimerID(handle);

    // 送る前に回数を確定しておく(受け取った側が、処理関数の中ですぐ読めるように)
    ERF_PORT_ENTER_CRITICAL();
    uint32_t generation = timer->generation;
    timer->retry_count = timer->fail_pending;
    ERF_PORT_EXIT_CRITICAL();

    // 失敗してもログは出さない(回数は送り先タスクの送信失敗回数に数えられる)
    erf_err_t err = erf_msg_post_quiet(timer->owner, timer->owner, timer->cmd, ERF_CMD_NONE,
                                       ERF_MSG_TYPE_U32, &generation, sizeof(generation));

    // 開始・停止と行き違った場合は、新しい動作の回数を書き換えない
    ERF_PORT_ENTER_CRITICAL();
    if (timer->generation == generation)
    {
        timer->fail_pending = (err == ERF_ERR_QUEUE_FULL) ? timer->fail_pending + 1 : 0;
    }
    ERF_PORT_EXIT_CRITICAL();

    if (err == ERF_ERR_QUEUE_FULL && !timer->reload)
    {
        // 1回のみのタイマは次の満了がないので、送れるまで短い間隔でやり直す。
        // (周期は次のerf_timer_start()で元に戻る)
        xTimerChangePeriod(handle, pdMS_TO_TICKS(RETRY_INTERVAL_MS) > 0 ? pdMS_TO_TICKS(RETRY_INTERVAL_MS) : 1, 0);
    }
}
// @}

/** @name グローバル関数 */
// @{
// タイマ生成 - ヘッダ参照
erf_timer_t erf_timer_create(erf_task_id_t owner, uint8_t cmd, uint32_t period_ms, bool reload)
{
    // pdMS_TO_TICKS()は32bitで計算するため、長い時間で桁あふれする。64bitで計算して範囲を確かめる
    uint64_t ticks = ((uint64_t)period_ms * configTICK_RATE_HZ) / 1000;
    if (cmd == ERF_CMD_NONE || ticks == 0 || ticks >= portMAX_DELAY || erf_task_get_slot(owner) == NULL)
    {
        return NULL;
    }

    struct erf_timer *timer = erf_port_alloc_zero(sizeof(struct erf_timer));
    if (timer == NULL)
    {
        return NULL;
    }
    timer->owner = owner;
    timer->cmd = cmd;
    timer->reload = reload;
    timer->period = (TickType_t)ticks;
    timer->handle = xTimerCreate("erf_timer", timer->period, reload ? pdTRUE : pdFALSE, timer, timer_callback);
    if (timer->handle == NULL)
    {
        erf_port_free(timer);
        return NULL;
    }
    return timer;
}

// タイマ開始 - ヘッダ参照
erf_err_t erf_timer_start(erf_timer_t timer)
{
    if (timer == NULL)
    {
        return ERF_ERR_INVALID_ARG;
    }
    if (ERF_PORT_IN_ISR())
    {
        return ERF_ERR_INVALID_STATE;
    }

    // 番号を進めてから開始を指示する。これより前に送られた満了は、番号が古いので見分けられる。
    // 開始時刻は指示より前に読む。指示の直前に送られた満了が新しい番号を持っていても、
    // 開始から1周期たっていないので erf_timer_is_current() が古いと判定できる。
    TickType_t now = xTaskGetTickCount();
    ERF_PORT_ENTER_CRITICAL();
    timer->generation++;
    timer->start_tick = now;
    timer->running = true;
    timer->fail_pending = 0;
    timer->retry_count = 0;
    ERF_PORT_EXIT_CRITICAL();

    // 周期の設定と開始を兼ねる(動作中なら計り直し。満了の再送で縮めた周期も元に戻る)
    if (xTimerChangePeriod(timer->handle, timer->period, 0) != pdPASS)
    {
        ERF_PORT_ENTER_CRITICAL();
        timer->generation++;
        timer->running = false;
        ERF_PORT_EXIT_CRITICAL();
        return ERF_FAIL;
    }
    return ERF_OK;
}

// タイマ停止 - ヘッダ参照
erf_err_t erf_timer_stop(erf_timer_t timer)
{
    if (timer == NULL)
    {
        return ERF_ERR_INVALID_ARG;
    }
    if (ERF_PORT_IN_ISR())
    {
        return ERF_ERR_INVALID_STATE;
    }

    // 停止の指示に失敗しても、これ以降の満了は古いものとして見分けられる
    ERF_PORT_ENTER_CRITICAL();
    timer->generation++;
    timer->running = false;
    ERF_PORT_EXIT_CRITICAL();
    return (xTimerStop(timer->handle, 0) == pdPASS) ? ERF_OK : ERF_FAIL;
}

// 満了メッセージが現在の動作によるものかの確認 - ヘッダ参照
bool erf_timer_is_current(erf_timer_t timer, const erf_msg_t *msg)
{
    if (timer == NULL || msg == NULL || msg->cmd != timer->cmd || msg->src != timer->owner
        || msg->type != ERF_MSG_TYPE_U32 || msg->length != sizeof(uint32_t))
    {
        return false;
    }

    ERF_PORT_ENTER_CRITICAL();
    bool running = timer->running;
    uint32_t generation = timer->generation;
    TickType_t start_tick = timer->start_tick;
    ERF_PORT_EXIT_CRITICAL();

    return running
           && msg->value.u32 == generation
           && (TickType_t)(xTaskGetTickCount() - start_tick) >= timer->period;
}

// 直近の満了が届くまでに送れなかった回数の取得 - ヘッダ参照
uint32_t erf_timer_get_retry_count(erf_timer_t timer)
{
    if (timer == NULL)
    {
        return 0;
    }
    ERF_PORT_ENTER_CRITICAL();
    uint32_t count = timer->retry_count;
    ERF_PORT_EXIT_CRITICAL();
    return count;
}
// @}

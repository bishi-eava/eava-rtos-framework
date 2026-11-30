/**
 * @file    erf_debug.c
 * @brief   デバッグ支援
 *
 * @date    2026-10-28
 *          Copyright (c) 2026 eava,LLC.
 */

#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"

#include "erf_port.h"
#include "erf_debug.h"
#include "erf_internal.h"

/// CPU使用率を出力するか(設定値で有効、かつFreeRTOSの必要な機能が有効なとき)
#if ERF_DEBUG_CPU_USAGE && configUSE_TRACE_FACILITY && configGENERATE_RUN_TIME_STATS
#define CPU_USAGE_ENABLED 1
#else
#define CPU_USAGE_ENABLED 0
#endif

#if CPU_USAGE_ENABLED
/// 実行時間カウンタの型(FreeRTOSの版により定義が異なる)
#ifdef configRUN_TIME_COUNTER_TYPE
typedef configRUN_TIME_COUNTER_TYPE run_time_t;
#else
typedef uint32_t run_time_t;
#endif

/// アイドルタスクを数える最大コア数
#define IDLE_CORE_MAX 2

/** @name ローカル変数 */
// @{
/// 前回表示時の実行時間(登録タスクごと)
static run_time_t prev_task_time[ERF_TASK_MAX];

/// 前回表示時の実行時間(アイドルタスク、コアごと)
static run_time_t prev_idle_time[IDLE_CORE_MAX];

/// 前回表示時の総時間
static run_time_t prev_total_time = 0;
// @}

/** @name ローカル関数 */
// @{
/**
 * @brief   使用率計算
 * @param   now : 今回の実行時間
 * @param   prev : 前回の実行時間
 * @param   total : 前回から今回までの総時間
 * @return  使用率 [0.1%単位]。1コアを100%とする
 */
static unsigned calc_usage(run_time_t now, run_time_t prev, run_time_t total)
{
    if (total == 0)
    {
        return 0;
    }
    // カウンタが一周しても、符号なしの引き算で差は正しく求まる
    return (unsigned)(((uint64_t)(run_time_t)(now - prev) * 1000) / total);
}
// @}
#endif // CPU_USAGE_ENABLED

// タスク状態表示 - ヘッダ参照
void erf_debug_print_tasks(void)
{
#if CPU_USAGE_ENABLED
    // 全タスクの実行時間を取得する(取得中はスケジューラが止まる)。余裕を持たせて確保する
    UBaseType_t status_max = uxTaskGetNumberOfTasks() + 4;
    UBaseType_t status_num = 0;
    run_time_t total_time = 0;
    TaskStatus_t *status = erf_port_alloc_zero(status_max * sizeof(TaskStatus_t));
    if (status != NULL)
    {
        status_num = uxTaskGetSystemState(status, status_max, &total_time);
    }
    run_time_t total_delta = (run_time_t)(total_time - prev_total_time);

    printf("id  name              state  pri   cpu%%  stack_free  queue(now/max/len)  send_fail  discard\n");
#else
    printf("id  name              state  pri  stack_free  queue(now/max/len)  send_fail  discard\n");
#endif

    for (erf_task_id_t id = 0; id < ERF_TASK_MAX; id++)
    {
        erf_task_slot_t *slot = erf_task_get_slot(id);
        if (slot == NULL)
        {
            continue;
        }

        ERF_PORT_ENTER_CRITICAL();
        uint32_t send_fail_count = slot->send_fail_count;
        uint32_t discard_count = slot->discard_count;
        UBaseType_t queue_max = slot->queue_max;
        ERF_PORT_EXIT_CRITICAL();

        unsigned priority = 0;
        unsigned stack_free = 0;
        if (slot->handle != NULL)
        {
            priority = (unsigned)uxTaskPriorityGet(slot->handle);
            stack_free = (unsigned)uxTaskGetStackHighWaterMark(slot->handle);
        }

        printf("%-3u %-16s  %5u  %3u  ", (unsigned)id, slot->def->name, (unsigned)slot->state, priority);
#if CPU_USAGE_ENABLED
        unsigned usage = 0;
        for (UBaseType_t i = 0; i < status_num; i++)
        {
            if (status[i].xHandle == slot->handle)
            {
                usage = calc_usage(status[i].ulRunTimeCounter, prev_task_time[id], total_delta);
                prev_task_time[id] = status[i].ulRunTimeCounter;
                break;
            }
        }
        printf("%3u.%u  ", usage / 10, usage % 10);
#endif
        printf("%10u  %5u/%3u/%3u        %9u  %7u\n",
               stack_free,
               (unsigned)uxQueueMessagesWaiting(slot->queue),
               (unsigned)queue_max,
               (unsigned)slot->def->queue_len,
               (unsigned)send_fail_count,
               (unsigned)discard_count);
    }

#if CPU_USAGE_ENABLED
    // アイドルタスクの割合が全体の余裕を表す。コアごとのハンドルで見分ける
    printf("idle :");
    for (int core = 0; core < ERF_PORT_CORE_NUM && core < IDLE_CORE_MAX; core++)
    {
        TaskHandle_t idle = erf_port_get_idle_task(core);
        for (UBaseType_t i = 0; i < status_num; i++)
        {
            if (status[i].xHandle == idle)
            {
                unsigned usage = calc_usage(status[i].ulRunTimeCounter, prev_idle_time[core], total_delta);
                prev_idle_time[core] = status[i].ulRunTimeCounter;
                printf(" core%d %u.%u%%", core, usage / 10, usage % 10);
                break;
            }
        }
    }
    printf("\n");
    if (status_num > 0)
    {
        // 取得できなかった回は前回値を進めない(次回の割合が狂うため)
        prev_total_time = total_time;
    }
    if (status != NULL)
    {
        erf_port_free(status);
    }
#endif

    printf("heap free : %u (min %u), msg alloc outstanding : %d\n",
           (unsigned)erf_port_get_free_heap(),
           (unsigned)erf_port_get_min_free_heap(),
           (int)erf_msg_get_alloc_count());
}

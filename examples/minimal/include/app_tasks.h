/**
 * @file    app_tasks.h
 * @brief   タスクID一覧
 * @details アプリ内の全タスクIDをここで一元管理する。タスク追加時はここに1行追加する。
 *
 * @date    2026-10-28
 *          Copyright (c) 2026 eava,LLC.
 */
#ifndef __APP_TASKS_H__
#define __APP_TASKS_H__

/// タスクID
typedef enum
{
    /// LEDタスク
    TASK_ID_LED = 0,
    /// ボタンタスク
    TASK_ID_BUTTON,
    /// ログタスク
    TASK_ID_LOG,
    /// タスク数
    TASK_ID_NUM
} app_task_id_t;

#endif // __APP_TASKS_H__

/**
 * @file    erf_task.c
 * @brief   タスク定義・起動
 * @details タスク登録テーブルの管理と、標準タスクのメインループ。
 *
 * @date    2026-10-28
 *          Copyright (c) 2026 eava,LLC.
 */

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"

#include "erf_port.h"
#include "erf_task.h"
#include "erf_debug.h"
#include "erf_internal.h"

/** @name ローカル変数 */
// @{
/// ログ表示タグ
static const char *logtag = "erf_task";

/// タスク登録情報(添字がタスクID)
static erf_task_slot_t task_slot[ERF_TASK_MAX];
// @}

/** @name ローカル関数 */
// @{
/**
 * @brief   ステータス設定
 * @details 遷移先が不正(無効・範囲外)な場合は遷移せずエラーを出す。
 * @param   slot : 自タスクの登録情報
 * @param   next : 遷移先ステータス(ERF_STATE_KEEPなら何もしない)
 */
static void set_state(erf_task_slot_t *slot, erf_state_t next)
{
    const erf_task_def_t *def = slot->def;
    if (next == ERF_STATE_KEEP)
    {
        return;
    }
    if (next == ERF_STATE_INVALID || (def->state_table != NULL && next >= def->state_num))
    {
        ERF_LOGE(logtag, "invalid state : task=%s state=%u", def->name, (unsigned)next);
        return;
    }
    slot->state = next;
}

/**
 * @brief   メッセージ破棄
 * @details 破棄数を数える。PTR領域は呼び出し元のループで解放される。
 */
static void discard_message(erf_task_slot_t *slot, const erf_msg_t *msg)
{
    ERF_PORT_ENTER_CRITICAL();
    slot->discard_count++;
    ERF_PORT_EXIT_CRITICAL();
    ERF_LOGD(logtag, "discard : task=%s state=%u cmd=%u", slot->def->name, (unsigned)slot->state, (unsigned)msg->cmd);
}

/**
 * @brief   状態遷移テーブルによる処理
 * @details [現在のステータス][コマンド] の処理関数を呼び、戻り値のステータスへ遷移する。
 *          範囲外またはNULLの欄なら破棄する。
 */
static void dispatch_state_table(erf_task_slot_t *slot, erf_msg_t *msg)
{
    const erf_task_def_t *def = slot->def;
    erf_state_t state = slot->state;
    if (state >= def->state_num || msg->cmd >= def->cmd_num)
    {
        discard_message(slot, msg);
        return;
    }
    erf_state_handler_t handler = def->state_table[(size_t)state * def->cmd_num + msg->cmd];
    if (handler == NULL)
    {
        discard_message(slot, msg);
        return;
    }
    set_state(slot, handler(msg));
}

/**
 * @brief   標準タスク本体
 * @details on_init()の後、メッセージを待ち受けて状態遷移テーブルまたは on_message() で処理する。
 *          終了しない関数。PTR型メッセージの領域は処理の後(破棄した場合も)ここで解放する。
 * @param   arg : タスク定義
 */
static void task_entry(void *arg)
{
    const erf_task_def_t *def = (const erf_task_def_t *)arg;
    erf_task_slot_t *slot = &task_slot[def->id];

    slot->state = ERF_STATE_INIT;
    set_state(slot, (def->on_init != NULL) ? def->on_init() : ERF_STATE_STANDBY);

    erf_msg_t msg;
    while (true)
    {
        if (!erf_msg_receive(def->id, &msg, portMAX_DELAY))
        {
            continue;
        }
        if (msg.cmd == ERF_CMD_NONE)
        {
            discard_message(slot, &msg);
        }
        else if (def->state_table != NULL)
        {
            dispatch_state_table(slot, &msg);
        }
        else
        {
            def->on_message(&msg);
        }
        erf_msg_free(&msg);
    }
}

/**
 * @brief   キューの削除
 * @details 残っているメッセージのPTR領域を解放してから削除する。
 * @param   queue : 削除するキュー(NULLなら何もしない)
 */
static void delete_queue(QueueHandle_t queue)
{
    if (queue == NULL)
    {
        return;
    }
    erf_msg_t msg;
    while (xQueueReceive(queue, &msg, 0) == pdTRUE)
    {
        erf_msg_free(&msg);
    }
    vQueueDelete(queue);
}

/**
 * @brief   タスク定義の検証
 * @param   defs : タスク定義のポインタ配列
 * @param   index : 検証する要素
 * @return  ERF_OK : 正常 / それ以外 : 異常
 */
static erf_err_t validate_def(const erf_task_def_t *const defs[], size_t index)
{
    const erf_task_def_t *def = defs[index];
    if (def == NULL || def->id >= ERF_TASK_MAX || def->name == NULL || def->queue_len == 0)
    {
        return ERF_ERR_INVALID_ARG;
    }
    if (def->entry == NULL)
    {
        // 状態遷移テーブルと on_message はどちらか一方。
        // テーブルを指定したら寸法も正しいこと(待機までの行と、1つ以上のコマンド列)
        if (def->state_table != NULL)
        {
            if (def->on_message != NULL || def->state_num <= ERF_STATE_STANDBY || def->cmd_num == 0)
            {
                return ERF_ERR_INVALID_ARG;
            }
        }
        else if (def->on_message == NULL)
        {
            return ERF_ERR_INVALID_ARG;
        }
    }
    if (task_slot[def->id].def != NULL)
    {
        return ERF_ERR_INVALID_STATE;
    }
    for (size_t prev = 0; prev < index; prev++)
    {
        if (defs[prev]->id == def->id)
        {
            return ERF_ERR_INVALID_STATE;
        }
    }
    return ERF_OK;
}
// @}

/** @name フレームワーク内部関数 */
// @{
// タスク登録情報取得 - erf_internal.h参照
erf_task_slot_t *erf_task_get_slot(erf_task_id_t id)
{
    if (id >= ERF_TASK_MAX)
    {
        return NULL;
    }
    // 登録(erf_task_start_all)と同じ排他の中で確認する。登録済みなら全項目が揃っている
    ERF_PORT_ENTER_CRITICAL();
    bool registered = (task_slot[id].def != NULL);
    ERF_PORT_EXIT_CRITICAL();
    return registered ? &task_slot[id] : NULL;
}

// タスクの統計値取得 - erf_debug.h参照
erf_err_t erf_debug_get_task_stats(erf_task_id_t id, erf_debug_task_stats_t *stats)
{
    erf_task_slot_t *slot = erf_task_get_slot(id);
    if (stats == NULL)
    {
        return ERF_ERR_INVALID_ARG;
    }
    if (slot == NULL)
    {
        return ERF_ERR_NOT_FOUND;
    }
    ERF_PORT_ENTER_CRITICAL();
    stats->send_fail_count = slot->send_fail_count;
    stats->discard_count = slot->discard_count;
    stats->queue_max = (uint32_t)slot->queue_max;
    ERF_PORT_EXIT_CRITICAL();
    stats->queue_len = slot->def->queue_len;
    return ERF_OK;
}

// 送信結果の記録 - erf_internal.h参照
void erf_task_record_send(erf_task_slot_t *slot, bool sent, UBaseType_t waiting)
{
    ERF_PORT_ENTER_CRITICAL();
    if (!sent)
    {
        slot->send_fail_count++;
    }
    if (waiting > slot->queue_max)
    {
        slot->queue_max = waiting;
    }
    ERF_PORT_EXIT_CRITICAL();
}
// @}

/** @name グローバル関数 */
// @{
// タスク一括起動 - ヘッダ参照
erf_err_t erf_task_start_all(const erf_task_def_t *const defs[], size_t num)
{
    if (defs == NULL)
    {
        return ERF_ERR_INVALID_ARG;
    }

    // ----- 定義の検証
    for (size_t index = 0; index < num; index++)
    {
        erf_err_t err = validate_def(defs, index);
        if (err != ERF_OK)
        {
            ERF_LOGE(logtag, "invalid task definition : index=%u err=%d", (unsigned)index, (int)err);
            return err;
        }
    }

    // ----- 全キュー生成(タスク起動前に送り先を揃えておく)
    // 全て生成できてから登録する。登録後に取り消すことはないので、
    // 送信側(別コアのタスクや割り込み)が解放済みのキューを使うことはない。
    QueueHandle_t queues[ERF_TASK_MAX];
    for (size_t index = 0; index < num; index++)
    {
        queues[index] = xQueueCreate(defs[index]->queue_len, sizeof(erf_msg_t));
        if (queues[index] == NULL)
        {
            ERF_LOGE(logtag, "queue create error : %s", defs[index]->name);
            for (size_t done = 0; done < index; done++)
            {
                vQueueDelete(queues[done]);
            }
            return ERF_ERR_NO_MEM;
        }
    }

    // ----- 登録(送信側からは、全項目が揃った状態でのみ見える)
    // 重複の確認と登録を1つの排他の中で行う(複数のタスクから同時に呼ばれても、同じIDを二重に登録しない)。
    // 以前の起動失敗で取り消した登録のキューが残っていれば、入れ替えて後で片付ける
    QueueHandle_t orphans[ERF_TASK_MAX];
    bool conflict = false;
    ERF_PORT_ENTER_CRITICAL();
    for (size_t index = 0; index < num; index++)
    {
        if (task_slot[defs[index]->id].def != NULL)
        {
            conflict = true;
        }
    }
    if (!conflict)
    {
        for (size_t index = 0; index < num; index++)
        {
            const erf_task_def_t *def = defs[index];
            erf_task_slot_t *slot = &task_slot[def->id];
            orphans[index] = slot->queue;
            slot->queue = queues[index];
            slot->handle = NULL;
            slot->send_fail_count = 0;
            slot->queue_max = 0;
            slot->state = ERF_STATE_INIT;
            slot->discard_count = 0;
            slot->def = def; // def設定で登録完了とする
        }
    }
    ERF_PORT_EXIT_CRITICAL();

    if (conflict)
    {
        for (size_t index = 0; index < num; index++)
        {
            vQueueDelete(queues[index]);
        }
        ERF_LOGE(logtag, "task id already registered");
        return ERF_ERR_INVALID_STATE;
    }
    for (size_t index = 0; index < num; index++)
    {
        delete_queue(orphans[index]);
    }

    // ----- タスク生成・起動
    for (size_t index = 0; index < num; index++)
    {
        const erf_task_def_t *def = defs[index];
        TaskFunction_t func = (def->entry != NULL) ? def->entry : task_entry;
        BaseType_t created = erf_port_task_create(func, def->name, def->stack, (void *)def,
                                                  def->priority, &task_slot[def->id].handle, def->core);
        if (created != pdPASS)
        {
            ERF_LOGE(logtag, "task create error : %s", def->name);
            // 生成できなかったタスク以降の登録を取り消す(起動済みのタスクはそのまま動き続ける)。
            // キューはここでは削除しない。取り消しの直前に送り先を調べた送信側が、まだ使うかもしれないため。
            // 次にそのIDを登録するときに片付ける
            ERF_PORT_ENTER_CRITICAL();
            for (size_t rest = index; rest < num; rest++)
            {
                task_slot[defs[rest]->id].def = NULL;
            }
            ERF_PORT_EXIT_CRITICAL();
            return ERF_ERR_NO_MEM;
        }
        if (ERF_TASK_START_INTERVAL_MS > 0)
        {
            vTaskDelay(pdMS_TO_TICKS(ERF_TASK_START_INTERVAL_MS));
        }
    }
    return ERF_OK;
}

// 自タスクID取得 - ヘッダ参照
erf_task_id_t erf_task_self(void)
{
    TaskHandle_t current = xTaskGetCurrentTaskHandle();
    for (erf_task_id_t id = 0; id < ERF_TASK_MAX; id++)
    {
        if (task_slot[id].def != NULL && task_slot[id].handle == current)
        {
            return id;
        }
    }
    return ERF_TASK_NONE;
}

// タスク名取得 - ヘッダ参照
const char *erf_task_get_name(erf_task_id_t id)
{
    erf_task_slot_t *slot = erf_task_get_slot(id);
    return (slot != NULL) ? slot->def->name : NULL;
}

// 現在のステータス取得 - ヘッダ参照
erf_state_t erf_task_get_state(erf_task_id_t id)
{
    erf_task_slot_t *slot = erf_task_get_slot(id);
    return (slot != NULL) ? slot->state : ERF_STATE_INVALID;
}
// @}

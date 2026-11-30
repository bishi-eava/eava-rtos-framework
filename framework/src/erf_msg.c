/**
 * @file    erf_msg.c
 * @brief   タスク間メッセージ
 * @details 固定形式メッセージの送受信と、ポインタ送信用領域の管理。
 *
 * @date    2026-10-28
 *          Copyright (c) 2026 eava,LLC.
 */

#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"

#include "erf_port.h"
#include "erf_msg.h"
#include "erf_internal.h"

/** @name ローカル変数 */
// @{
/// ログ表示タグ
static const char *logtag = "erf_msg";

/// erf_msg_alloc()で確保し未解放の領域数
static int32_t alloc_count = 0;
// @}

/** @name ローカル関数 */
// @{
/**
 * @brief   メッセージ組み立て
 * @details 未使用バイトを0にしてから各項目を設定する。
 * @param   value : 値型は値の格納先、PTR型は送る領域そのもの
 * @return  ERF_OK : 正常終了
 * @return  ERF_ERR_INVALID_ARG : コマンド0、種別・長さの異常
 */
static erf_err_t build_message(erf_msg_t *msg, erf_task_id_t src, uint8_t cmd, uint8_t reply_cmd,
                               erf_msg_type_t type, const void *value, size_t length)
{
    memset(msg, 0, sizeof(erf_msg_t));
    if (cmd == ERF_CMD_NONE)
    {
        return ERF_ERR_INVALID_ARG;
    }
    msg->cmd = cmd;
    msg->reply_cmd = reply_cmd;
    msg->src = src;
    msg->type = (uint8_t)type;

    switch (type)
    {
        case ERF_MSG_TYPE_NONE:
            break;

        case ERF_MSG_TYPE_U8:
        case ERF_MSG_TYPE_U16:
        case ERF_MSG_TYPE_U32:
            if (length > sizeof(erf_msg_value_t) || (length > 0 && value == NULL))
            {
                return ERF_ERR_INVALID_ARG;
            }
            if (length > 0)
            {
                memcpy(msg->value.u8, value, length);
            }
            msg->length = (uint32_t)length;
            break;

        case ERF_MSG_TYPE_PTR:
            if (value == NULL)
            {
                return ERF_ERR_INVALID_ARG;
            }
            msg->value.p = (void *)value;
            msg->length = (uint32_t)length;
            break;

        default:
            return ERF_ERR_INVALID_ARG;
    }
    return ERF_OK;
}
// @}

/** @name フレームワーク内部関数 */
// @{
// メッセージ送信(内部共通・ログなし) - erf_internal.h参照
erf_err_t erf_msg_post_quiet(erf_task_id_t to, erf_task_id_t src, uint8_t cmd, uint8_t reply_cmd,
                             erf_msg_type_t type, const void *value, size_t length)
{
    if (ERF_PORT_IN_ISR())
    {
        // 割り込みからはerf_msg_send_from_isr()を使うこと。
        // 割り込みの中では領域を解放できないため、PTR型の領域はそのまま残る
        return ERF_ERR_INVALID_STATE;
    }

    erf_msg_t msg;
    erf_err_t err = build_message(&msg, src, cmd, reply_cmd, type, value, length);
    erf_task_slot_t *slot = erf_task_get_slot(to);
    if (err == ERF_OK && slot == NULL)
    {
        err = ERF_ERR_NOT_FOUND;
    }

    if (err == ERF_OK)
    {
        BaseType_t sent = xQueueSendToBack(slot->queue, &msg, 0);
        erf_task_record_send(slot, sent == pdTRUE, uxQueueMessagesWaiting(slot->queue));
        if (sent != pdTRUE)
        {
            err = ERF_ERR_QUEUE_FULL;
        }
    }

    // 所有権は受け取っているので、送れなかった領域はここで解放する
    if (err != ERF_OK && type == ERF_MSG_TYPE_PTR)
    {
        erf_msg_data_free((void *)value);
    }
    return err;
}

// メッセージ送信(内部共通) - erf_internal.h参照
erf_err_t erf_msg_post(erf_task_id_t to, erf_task_id_t src, uint8_t cmd, uint8_t reply_cmd,
                       erf_msg_type_t type, const void *value, size_t length)
{
    erf_err_t err = erf_msg_post_quiet(to, src, cmd, reply_cmd, type, value, length);
    if (err != ERF_OK && !ERF_PORT_IN_ISR())
    {
        ERF_LOGW(logtag, "send failed : to=%u cmd=%u err=%d", (unsigned)to, (unsigned)cmd, (int)err);
    }
    return err;
}
// @}

/** @name グローバル関数 */
// @{
// メッセージ送信(値) - ヘッダ参照
erf_err_t erf_msg_send(erf_task_id_t to, uint8_t cmd, erf_msg_type_t type, const void *value, size_t length)
{
    if (type == ERF_MSG_TYPE_PTR)
    {
        return ERF_ERR_INVALID_ARG;
    }
    return erf_msg_post(to, erf_task_self(), cmd, ERF_CMD_NONE, type, value, length);
}

// メッセージ送信(ポインタ) - ヘッダ参照
erf_err_t erf_msg_send_ptr(erf_task_id_t to, uint8_t cmd, void *data, size_t length)
{
    return erf_msg_post(to, erf_task_self(), cmd, ERF_CMD_NONE, ERF_MSG_TYPE_PTR, data, length);
}

// メッセージ送信(ISRから) - ヘッダ参照
erf_err_t erf_msg_send_from_isr(erf_task_id_t to, uint8_t cmd, erf_msg_type_t type, const void *value, size_t length,
                                BaseType_t *higher_priority_task_woken)
{
    if (!ERF_PORT_IN_ISR())
    {
        // タスクからはerf_msg_send()を使うこと
        return ERF_ERR_INVALID_STATE;
    }
    if (type == ERF_MSG_TYPE_PTR)
    {
        return ERF_ERR_INVALID_ARG;
    }

    erf_msg_t msg;
    erf_err_t err = build_message(&msg, ERF_TASK_NONE, cmd, ERF_CMD_NONE, type, value, length);
    if (err != ERF_OK)
    {
        return err;
    }
    erf_task_slot_t *slot = erf_task_get_slot(to);
    if (slot == NULL)
    {
        return ERF_ERR_NOT_FOUND;
    }

    BaseType_t sent = xQueueSendToBackFromISR(slot->queue, &msg, higher_priority_task_woken);
    erf_task_record_send(slot, sent == pdTRUE, uxQueueMessagesWaitingFromISR(slot->queue));
    return (sent == pdTRUE) ? ERF_OK : ERF_ERR_QUEUE_FULL;
}

// 要求送信(値) - ヘッダ参照
erf_err_t erf_msg_request(erf_task_id_t to, uint8_t cmd, erf_msg_type_t type, const void *value, size_t length,
                          uint8_t reply_cmd)
{
    if (type == ERF_MSG_TYPE_PTR)
    {
        return ERF_ERR_INVALID_ARG;
    }
    erf_task_id_t self = erf_task_self();
    if (reply_cmd != ERF_CMD_NONE && self == ERF_TASK_NONE)
    {
        // フレームワーク外(app_mainなど)からは応答を受け取れない
        return ERF_ERR_INVALID_STATE;
    }
    return erf_msg_post(to, self, cmd, reply_cmd, type, value, length);
}

// 要求送信(ポインタ) - ヘッダ参照
erf_err_t erf_msg_request_ptr(erf_task_id_t to, uint8_t cmd, void *data, size_t length, uint8_t reply_cmd)
{
    erf_task_id_t self = erf_task_self();
    if (reply_cmd != ERF_CMD_NONE && self == ERF_TASK_NONE && !ERF_PORT_IN_ISR())
    {
        // フレームワーク外(app_mainなど)からは応答を受け取れない。所有権は受け取っているので解放する
        erf_msg_data_free(data);
        return ERF_ERR_INVALID_STATE;
    }
    return erf_msg_post(to, self, cmd, reply_cmd, ERF_MSG_TYPE_PTR, data, length);
}

// 応答送信(値) - ヘッダ参照
erf_err_t erf_msg_reply(const erf_msg_t *req, erf_msg_type_t type, const void *value, size_t length)
{
    if (type == ERF_MSG_TYPE_PTR)
    {
        return ERF_ERR_INVALID_ARG;
    }
    if (req == NULL || req->src == ERF_TASK_NONE || req->reply_cmd == ERF_CMD_NONE)
    {
        return ERF_ERR_INVALID_STATE;
    }
    return erf_msg_post(req->src, erf_task_self(), req->reply_cmd, ERF_CMD_NONE, type, value, length);
}

// 応答送信(ポインタ) - ヘッダ参照
erf_err_t erf_msg_reply_ptr(const erf_msg_t *req, void *data, size_t length)
{
    if (req == NULL || req->src == ERF_TASK_NONE || req->reply_cmd == ERF_CMD_NONE)
    {
        erf_msg_data_free(data);
        return ERF_ERR_INVALID_STATE;
    }
    return erf_msg_post(req->src, erf_task_self(), req->reply_cmd, ERF_CMD_NONE, ERF_MSG_TYPE_PTR, data, length);
}

// メッセージ受信 - ヘッダ参照
bool erf_msg_receive(erf_task_id_t self, erf_msg_t *msg, TickType_t wait)
{
    erf_task_slot_t *slot = erf_task_get_slot(self);
    if (slot == NULL || msg == NULL)
    {
        return false;
    }
    return xQueueReceive(slot->queue, msg, wait) == pdTRUE;
}

// 受信データの種別と長さの確認 - ヘッダ参照
bool erf_msg_check(const erf_msg_t *msg, erf_msg_type_t type, size_t length)
{
    if (msg == NULL)
    {
        return false;
    }
    if (msg->type == (uint8_t)type && msg->length == length)
    {
        return true;
    }
    if (!ERF_PORT_IN_ISR())
    {
        ERF_LOGW(logtag, "unexpected data : cmd=%u src=%u type=%u length=%lu (expected type=%u length=%lu)",
                 (unsigned)msg->cmd, (unsigned)msg->src, (unsigned)msg->type, (unsigned long)msg->length,
                 (unsigned)type, (unsigned long)length);
    }
    return false;
}

// ポインタの取り出し(大きさ指定) - ヘッダ参照
void *erf_msg_get_ptr(const erf_msg_t *msg, size_t size)
{
    if (!erf_msg_check(msg, ERF_MSG_TYPE_PTR, size))
    {
        return NULL;
    }
    return msg->value.p;
}

// ポインタ送信用の領域確保 - ヘッダ参照
void *erf_msg_alloc(size_t size)
{
    void *data = erf_port_alloc_zero(size);
    if (data == NULL)
    {
        ERF_LOGE(logtag, "alloc failed : size=%u", (unsigned)size);
        return NULL;
    }
    ERF_PORT_ENTER_CRITICAL();
    alloc_count++;
    ERF_PORT_EXIT_CRITICAL();
    return data;
}

// メッセージのポインタ領域解放 - ヘッダ参照
void erf_msg_free(erf_msg_t *msg)
{
    if (msg == NULL || msg->type != ERF_MSG_TYPE_PTR)
    {
        return;
    }
    erf_msg_data_free(msg->value.p);
    msg->value.p = NULL;
    msg->type = ERF_MSG_TYPE_NONE;
}

// 所有権の引き取り - ヘッダ参照
void *erf_msg_take(erf_msg_t *msg)
{
    if (msg == NULL || msg->type != ERF_MSG_TYPE_PTR)
    {
        return NULL;
    }
    void *data = msg->value.p;
    msg->value.p = NULL;
    msg->type = ERF_MSG_TYPE_NONE;
    return data;
}

// 引き取った領域の解放 - ヘッダ参照
void erf_msg_data_free(void *data)
{
    if (data == NULL)
    {
        return;
    }
    erf_port_free(data);
    ERF_PORT_ENTER_CRITICAL();
    alloc_count--;
    ERF_PORT_EXIT_CRITICAL();
}

// 未解放領域数の取得 - ヘッダ参照
int32_t erf_msg_get_alloc_count(void)
{
    return alloc_count;
}
// @}

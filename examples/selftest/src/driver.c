/**
 * @file    driver.c
 * @brief   自己診断 進行役
 * @details 独自ループ(entry)のタスクとして動き、フレームワークの機能を順に試して
 *          項目ごとに "RESULT <名前> : PASS/FAIL" を出力する。
 *          進行役はコア0、検査対象のタスクはコア1で動くので、やり取りはすべてコアをまたぐ。
 *
 * @date    2026-11-12
 *          Copyright (c) 2026 eava,LLC.
 */

#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"

#include "erf.h"
#include "selftest.h"

/// 相手のタスクが処理し終えるのを待つ時間 [ms]
#define SETTLE_MS 20
/// 応答を待つ時間 [ms]
#define REPLY_WAIT_MS 200

/// 条件の確認。成り立たなければ行番号と条件を出力し、その項目を不合格にする
#define CHECK(cond)                                                    \
    do                                                                 \
    {                                                                  \
        if (!(cond))                                                   \
        {                                                              \
            printf("  check failed (line %d) : %s\n", __LINE__, #cond); \
            test_ok = false;                                           \
        }                                                              \
    } while (0)

// プロトタイプ宣言
static void driver_entry(void *arg);

/** @name ローカル変数 */
// @{
/// 実行中の項目が合格か
static bool test_ok = true;

/// 不合格の項目数
static int fail_count = 0;

/// 想定外に届いたメッセージの数
static uint32_t stray_count = 0;
// @}

/// 進行役の定義 - ヘッダ参照
const erf_task_def_t driver_task_def =
{
    .id = TASK_ID_DRIVER,
    .name = "driver_task",
    .stack = 8192,
    .priority = 5,
    .core = 0,
    .queue_len = 8,
    .entry = driver_entry,
};

/** @name 補助関数 */
// @{
/**
 * @brief   項目の開始
 * @details 前の項目の残りのメッセージがあれば、想定外として数えて捨てる。
 */
static void begin(const char *title)
{
    erf_msg_t msg;
    while (erf_msg_receive(TASK_ID_DRIVER, &msg, 0))
    {
        stray_count++;
        erf_msg_free(&msg);
    }
    printf("TEST %s\n", title);
    test_ok = true;
}

/**
 * @brief   項目の結果出力
 */
static void end(const char *name)
{
    printf("RESULT %-18s : %s\n", name, test_ok ? "PASS" : "FAIL");
    if (!test_ok)
    {
        fail_count++;
    }
}

/**
 * @brief   待ち
 */
static void wait_ms(uint32_t ms)
{
    vTaskDelay(pdMS_TO_TICKS(ms));
}

/**
 * @brief   タスクの統計値取得
 */
static erf_debug_task_stats_t stats_of(erf_task_id_t id)
{
    erf_debug_task_stats_t stats = {0};
    CHECK(erf_debug_get_task_stats(id, &stats) == ERF_OK);
    return stats;
}
// @}

// ============================================================ 1. タスクの情報・独自ループ

static void test_identity(void)
{
    begin("identity / custom loop");
    CHECK(erf_task_self() == TASK_ID_DRIVER);
    CHECK(erf_task_get_name(TASK_ID_DRIVER) != NULL && strcmp(erf_task_get_name(TASK_ID_DRIVER), "driver_task") == 0);
    CHECK(erf_task_get_name(TASK_ID_NUM) == NULL);
    // 独自ループのタスクは INIT のまま。on_init を指定しないタスクは待機になる
    CHECK(erf_task_get_state(TASK_ID_DRIVER) == ERF_STATE_INIT);
    CHECK(erf_task_get_state(TASK_ID_SM) == SM_STATE_STANDBY);
    CHECK(erf_task_get_state(TASK_ID_TMR) == ERF_STATE_STANDBY);
    CHECK(erf_task_get_state(TASK_ID_NUM) == ERF_STATE_INVALID);

    erf_debug_task_stats_t stats;
    CHECK(erf_debug_get_task_stats(TASK_ID_NUM, &stats) == ERF_ERR_NOT_FOUND);
    CHECK(erf_debug_get_task_stats(TASK_ID_ECHO, NULL) == ERF_ERR_INVALID_ARG);
    CHECK(erf_debug_get_task_stats(TASK_ID_ECHO, &stats) == ERF_OK && stats.queue_len == 8);

    // 受信待ちの時間切れ
    erf_msg_t msg;
    int64_t start = esp_timer_get_time();
    CHECK(!erf_msg_receive(TASK_ID_DRIVER, &msg, pdMS_TO_TICKS(30)));
    int64_t elapsed_ms = (esp_timer_get_time() - start) / 1000;
    CHECK(elapsed_ms >= 28 && elapsed_ms <= 60);
    end("identity");
}

// ============================================================ 2. 値型の送信と応答

/**
 * @brief   値を要求として送り、同じ内容の応答が返ることを確かめる
 */
static void round_trip(erf_msg_type_t type, const void *value, size_t length)
{
    erf_msg_value_t expected = {0};
    if (length > 0)
    {
        memcpy(expected.u8, value, length);
    }
    CHECK(erf_msg_request(TASK_ID_ECHO, ECHO_CMD_VALUE, type, value, length, DRIVER_CMD_REPLY) == ERF_OK);

    erf_msg_t msg;
    bool received = erf_msg_receive(TASK_ID_DRIVER, &msg, pdMS_TO_TICKS(REPLY_WAIT_MS));
    CHECK(received);
    if (received)
    {
        CHECK(msg.cmd == DRIVER_CMD_REPLY);
        CHECK(msg.src == TASK_ID_ECHO);
        CHECK(msg.reply_cmd == ERF_CMD_NONE);
        CHECK(msg.type == type);
        CHECK(msg.length == length);
        // 未使用バイトは0になっていること
        CHECK(msg.value.u32 == expected.u32);
        erf_msg_free(&msg);
    }
}

static void test_values(void)
{
    begin("value types / request-reply (cross core)");
    static const uint8_t u8[3] = {0xA1, 0xB2, 0xC3};
    static const uint16_t u16[2] = {0x1234, 0xFEDC};
    static const uint32_t u32 = 0xCAFEF00D;
    round_trip(ERF_MSG_TYPE_NONE, NULL, 0);
    round_trip(ERF_MSG_TYPE_U8, u8, sizeof(u8));
    round_trip(ERF_MSG_TYPE_U16, u16, sizeof(u16));
    round_trip(ERF_MSG_TYPE_U32, &u32, sizeof(u32));
    end("value_types");
}

// ============================================================ 3. ポインタ渡し

/**
 * @brief   領域を確保して折り返し役へ送り、応答メッセージを受け取る
 * @return  受信できたか
 */
static bool pointer_round_trip(erf_msg_t *reply)
{
    uint8_t *data = erf_msg_alloc(64);
    CHECK(data != NULL);
    if (data == NULL)
    {
        return false;
    }
    for (int i = 0; i < 64; i++)
    {
        data[i] = (uint8_t)i;
    }
    CHECK(erf_msg_request_ptr(TASK_ID_ECHO, ECHO_CMD_PTR, data, 64, DRIVER_CMD_REPLY) == ERF_OK);
    bool received = erf_msg_receive(TASK_ID_DRIVER, reply, pdMS_TO_TICKS(REPLY_WAIT_MS));
    CHECK(received);
    if (received)
    {
        CHECK(reply->type == ERF_MSG_TYPE_PTR && reply->length == 64 && reply->src == TASK_ID_ECHO);
        if (reply->type == ERF_MSG_TYPE_PTR)
        {
            const uint8_t *p = reply->value.p;
            // 折り返し役が引き取って先頭を反転し、同じ領域で返してくる
            CHECK(p[0] == 0xFF && p[1] == 1 && p[63] == 63);
        }
    }
    return received;
}

static void test_pointer(void)
{
    begin("pointer passing / ownership");
    int32_t base = erf_msg_get_alloc_count();
    erf_msg_t msg;

    // 受信側で解放する(独自ループなので自分で erf_msg_free を呼ぶ)
    if (pointer_round_trip(&msg))
    {
        CHECK(erf_msg_get_alloc_count() == base + 1);
        erf_msg_free(&msg);
        CHECK(erf_msg_get_alloc_count() == base);
        CHECK(msg.type == ERF_MSG_TYPE_NONE && msg.value.p == NULL);
        erf_msg_free(&msg); // 2回目は何もしない
        CHECK(erf_msg_get_alloc_count() == base);
    }

    // 引き取ってから自分で解放する
    if (pointer_round_trip(&msg))
    {
        void *taken = erf_msg_take(&msg);
        CHECK(taken != NULL);
        erf_msg_free(&msg); // 引き取った後は何もしない
        CHECK(erf_msg_get_alloc_count() == base + 1);
        erf_msg_data_free(taken);
        CHECK(erf_msg_get_alloc_count() == base);
        CHECK(erf_msg_take(&msg) == NULL);
    }

    // 標準タスクが受け取った領域は、処理関数の後にフレームワークが解放する
    uint32_t sink_before = echo_record.sink_count;
    void *data = erf_msg_alloc(16);
    CHECK(data != NULL);
    CHECK(erf_msg_send_ptr(TASK_ID_ECHO, ECHO_CMD_SINK, data, 16) == ERF_OK);
    wait_ms(SETTLE_MS);
    CHECK(echo_record.sink_count == sink_before + 1);
    CHECK(erf_msg_get_alloc_count() == base);
    end("pointer");
}

// ============================================================ 受信データの確認と取り出し

/// 取り出しの検査に使う64byteの型(pointer_round_trip が送る大きさと同じ)
typedef struct
{
    uint8_t bytes[64];
} check_block_t;

static void test_data_check(void)
{
    begin("data check / typed access");
    int32_t base = erf_msg_get_alloc_count();
    erf_msg_t msg;

    // 型名指定の確保 : 型の大きさで確保され、0で埋まっている
    check_block_t *block = erf_msg_alloc_data(check_block_t);
    CHECK(block != NULL);
    if (block != NULL)
    {
        CHECK(erf_msg_get_alloc_count() == base + 1);
        CHECK(block->bytes[0] == 0 && block->bytes[63] == 0);
        erf_msg_data_free(block);
    }
    CHECK(erf_msg_get_alloc_count() == base);

    // PTR型 : 種別と長さが合う時だけ取り出せる。取り出しても所有権は移らない
    if (pointer_round_trip(&msg))
    {
        CHECK(erf_msg_check(&msg, ERF_MSG_TYPE_PTR, 64));
        CHECK(!erf_msg_check(&msg, ERF_MSG_TYPE_PTR, 63));
        CHECK(!erf_msg_check(&msg, ERF_MSG_TYPE_U32, 4));
        CHECK(erf_msg_get_ptr(&msg, 64) == msg.value.p);
        CHECK(erf_msg_get_ptr(&msg, 65) == NULL);
        CHECK(erf_msg_get_ptr(&msg, 0) == NULL);
        check_block_t *got = erf_msg_get_data(&msg, check_block_t);
        CHECK(got != NULL && (void *)got == msg.value.p);
        if (got != NULL)
        {
            CHECK(got->bytes[1] == 1 && got->bytes[63] == 63);
        }
        CHECK(erf_msg_get_data(&msg, uint32_t) == NULL);
        CHECK(msg.type == ERF_MSG_TYPE_PTR && erf_msg_get_alloc_count() == base + 1);
        erf_msg_free(&msg);
        CHECK(erf_msg_get_alloc_count() == base);
        // 解放後(データなし)は取り出せない
        CHECK(erf_msg_get_ptr(&msg, 64) == NULL);
    }

    // 値型 : 種別と長さの両方が合う時だけ true
    uint32_t value = 0x12345678;
    CHECK(erf_msg_request(TASK_ID_ECHO, ECHO_CMD_VALUE, ERF_MSG_TYPE_U32, &value, sizeof(value), DRIVER_CMD_REPLY)
          == ERF_OK);
    if (erf_msg_receive(TASK_ID_DRIVER, &msg, pdMS_TO_TICKS(REPLY_WAIT_MS)))
    {
        CHECK(erf_msg_check(&msg, ERF_MSG_TYPE_U32, sizeof(uint32_t)));
        // 不一致の警告ログを1回だけ表示して確かめる(ほかは main.c の設定で表示を止めてある)
        esp_log_level_set("erf_msg", ESP_LOG_WARN);
        CHECK(!erf_msg_check(&msg, ERF_MSG_TYPE_U32, 2));
        esp_log_level_set("erf_msg", ESP_LOG_NONE);
        CHECK(!erf_msg_check(&msg, ERF_MSG_TYPE_U16, 4));
        CHECK(!erf_msg_check(&msg, ERF_MSG_TYPE_NONE, 0));
        CHECK(erf_msg_get_ptr(&msg, 4) == NULL);
        erf_msg_free(&msg);
    }
    else
    {
        CHECK(false);
    }

    uint8_t bytes[2] = {0x11, 0x22};
    CHECK(erf_msg_request(TASK_ID_ECHO, ECHO_CMD_VALUE, ERF_MSG_TYPE_U8, bytes, sizeof(bytes), DRIVER_CMD_REPLY)
          == ERF_OK);
    if (erf_msg_receive(TASK_ID_DRIVER, &msg, pdMS_TO_TICKS(REPLY_WAIT_MS)))
    {
        CHECK(erf_msg_check(&msg, ERF_MSG_TYPE_U8, 2));
        CHECK(!erf_msg_check(&msg, ERF_MSG_TYPE_U8, 4));
        erf_msg_free(&msg);
    }
    else
    {
        CHECK(false);
    }

    CHECK(erf_msg_request(TASK_ID_ECHO, ECHO_CMD_VALUE, ERF_MSG_TYPE_NONE, NULL, 0, DRIVER_CMD_REPLY) == ERF_OK);
    if (erf_msg_receive(TASK_ID_DRIVER, &msg, pdMS_TO_TICKS(REPLY_WAIT_MS)))
    {
        CHECK(erf_msg_check(&msg, ERF_MSG_TYPE_NONE, 0));
        CHECK(!erf_msg_check(&msg, ERF_MSG_TYPE_U8, 0));
        erf_msg_free(&msg);
    }
    else
    {
        CHECK(false);
    }

    // NULL
    CHECK(!erf_msg_check(NULL, ERF_MSG_TYPE_NONE, 0));
    CHECK(erf_msg_get_ptr(NULL, 4) == NULL);
    CHECK(erf_msg_get_alloc_count() == base);
    end("data_check");
}

// ============================================================ 4. キューの順序と満杯

static void test_queue(void)
{
    begin("queue order / full");
    int32_t base = erf_msg_get_alloc_count();
    CHECK(erf_msg_send(TASK_ID_ECHO, ECHO_CMD_RESET, ERF_MSG_TYPE_NONE, NULL, 0) == ERF_OK);
    wait_ms(SETTLE_MS);
    erf_debug_task_stats_t before = stats_of(TASK_ID_ECHO);

    // 折り返し役を止めておき、キュー長ちょうどまで送る
    uint32_t pause_ms = 150;
    CHECK(erf_msg_send(TASK_ID_ECHO, ECHO_CMD_PAUSE, ERF_MSG_TYPE_U32, &pause_ms, sizeof(pause_ms)) == ERF_OK);
    wait_ms(SETTLE_MS);
    for (uint32_t i = 0; i < before.queue_len; i++)
    {
        CHECK(erf_msg_send(TASK_ID_ECHO, ECHO_CMD_RECORD, ERF_MSG_TYPE_U32, &i, sizeof(i)) == ERF_OK);
    }
    // 満杯 : 値型もポインタ型も送れない。ポインタ型の領域はフレームワークが解放する
    uint32_t extra = 99;
    CHECK(erf_msg_send(TASK_ID_ECHO, ECHO_CMD_RECORD, ERF_MSG_TYPE_U32, &extra, sizeof(extra)) == ERF_ERR_QUEUE_FULL);
    void *data = erf_msg_alloc(16);
    CHECK(data != NULL);
    CHECK(erf_msg_send_ptr(TASK_ID_ECHO, ECHO_CMD_SINK, data, 16) == ERF_ERR_QUEUE_FULL);
    CHECK(erf_msg_get_alloc_count() == base);

    wait_ms(pause_ms + 100);
    // 送った順に、送れた分だけ届いていること
    CHECK(echo_record.count == before.queue_len);
    for (uint32_t i = 0; i < before.queue_len && i < RECORD_MAX; i++)
    {
        CHECK(echo_record.values[i] == i);
    }
    CHECK(echo_record.sink_count == 0);
    erf_debug_task_stats_t after = stats_of(TASK_ID_ECHO);
    CHECK(after.send_fail_count == before.send_fail_count + 2);
    CHECK(after.queue_max == after.queue_len);
    end("queue");
}

// ============================================================ 5. 送信のエラー

static void test_errors(void)
{
    begin("send errors");
    int32_t base = erf_msg_get_alloc_count();
    erf_debug_task_stats_t before = stats_of(TASK_ID_ECHO);
    uint32_t record_before = echo_record.count;
    uint32_t value = 1;

    CHECK(erf_msg_send(TASK_ID_NUM, ECHO_CMD_RECORD, ERF_MSG_TYPE_NONE, NULL, 0) == ERF_ERR_NOT_FOUND);
    CHECK(erf_msg_send(ERF_TASK_MAX, ECHO_CMD_RECORD, ERF_MSG_TYPE_NONE, NULL, 0) == ERF_ERR_NOT_FOUND);
    CHECK(erf_msg_send(TASK_ID_ECHO, ERF_CMD_NONE, ERF_MSG_TYPE_NONE, NULL, 0) == ERF_ERR_INVALID_ARG);
    CHECK(erf_msg_send(TASK_ID_ECHO, ECHO_CMD_RECORD, ERF_MSG_TYPE_U32, &value, 5) == ERF_ERR_INVALID_ARG);
    CHECK(erf_msg_send(TASK_ID_ECHO, ECHO_CMD_RECORD, ERF_MSG_TYPE_U32, NULL, 4) == ERF_ERR_INVALID_ARG);
    CHECK(erf_msg_send(TASK_ID_ECHO, ECHO_CMD_RECORD, ERF_MSG_TYPE_PTR, &value, 4) == ERF_ERR_INVALID_ARG);
    CHECK(erf_msg_send_ptr(TASK_ID_ECHO, ECHO_CMD_SINK, NULL, 4) == ERF_ERR_INVALID_ARG);

    // 送れなかったポインタ型の領域は解放される
    void *data = erf_msg_alloc(8);
    CHECK(data != NULL);
    CHECK(erf_msg_send_ptr(TASK_ID_NUM, ECHO_CMD_SINK, data, 8) == ERF_ERR_NOT_FOUND);
    CHECK(erf_msg_get_alloc_count() == base);

    // 応答不要の要求へは応答できない
    erf_msg_t no_reply = {0};
    no_reply.cmd = ECHO_CMD_VALUE;
    no_reply.src = TASK_ID_ECHO;
    CHECK(erf_msg_reply(&no_reply, ERF_MSG_TYPE_NONE, NULL, 0) == ERF_ERR_INVALID_STATE);
    CHECK(erf_msg_reply(NULL, ERF_MSG_TYPE_NONE, NULL, 0) == ERF_ERR_INVALID_STATE);
    data = erf_msg_alloc(8);
    CHECK(data != NULL);
    CHECK(erf_msg_reply_ptr(&no_reply, data, 8) == ERF_ERR_INVALID_STATE);
    CHECK(erf_msg_get_alloc_count() == base);

    // フレームワーク外のタスク(app_main)からの応答付きの要求
    CHECK(main_request_result == ERF_ERR_INVALID_STATE);
    CHECK(main_request_ptr_result == ERF_ERR_INVALID_STATE);

    // どれも届いておらず、統計にも数えられていないこと
    wait_ms(SETTLE_MS);
    erf_debug_task_stats_t after = stats_of(TASK_ID_ECHO);
    CHECK(echo_record.count == record_before);
    CHECK(echo_record.sink_count == 0);
    CHECK(after.send_fail_count == before.send_fail_count);
    CHECK(after.discard_count == before.discard_count);
    end("send_errors");
}

// ============================================================ 6. 状態遷移テーブル

/**
 * @brief   検査対象へコマンドを送り、処理後のステータスを確かめる
 */
static void sm_step(uint8_t cmd, erf_state_t expected_state)
{
    CHECK(erf_msg_send(TASK_ID_SM, cmd, ERF_MSG_TYPE_NONE, NULL, 0) == ERF_OK);
    wait_ms(SETTLE_MS);
    CHECK(erf_task_get_state(TASK_ID_SM) == expected_state);
}

/**
 * @brief   検査対象へ領域を送る
 */
static void sm_send_ptr(void)
{
    uint8_t *data = erf_msg_alloc(16);
    CHECK(data != NULL);
    if (data != NULL)
    {
        data[0] = 0x5A;
        CHECK(erf_msg_send_ptr(TASK_ID_SM, SM_CMD_PTR, data, 16) == ERF_OK);
    }
    wait_ms(SETTLE_MS);
}

static void test_state_table(void)
{
    begin("state table (5 states x 8 commands)");
    int32_t base = erf_msg_get_alloc_count();
    erf_debug_task_stats_t before = stats_of(TASK_ID_SM);
    CHECK(erf_task_get_state(TASK_ID_SM) == SM_STATE_STANDBY);

    sm_step(SM_CMD_GO_B, SM_STATE_STANDBY);    // 待機では受け付けない → 破棄
    sm_step(SM_CMD_KEEP, SM_STATE_STANDBY);    // 処理2、遷移しない
    sm_step(SM_CMD_GO_A, SM_STATE_A);          // 処理1
    sm_step(SM_CMD_KEEP, SM_STATE_A);          // 処理2
    sm_step(SM_CMD_BAD_STATE, SM_STATE_A);     // 処理4、範囲外のステータスを返す → 遷移しない
    sm_step(SM_CMD_ZERO_STATE, SM_STATE_A);    // 処理5、0を返す → 遷移しない
    sm_send_ptr();                             // 処理6、領域は処理後に解放される
    CHECK(erf_msg_get_alloc_count() == base);
    sm_step(SM_CMD_GO_B, SM_STATE_B);          // 処理3
    sm_send_ptr();                             // Bでは受け付けない → 破棄。領域は解放される
    CHECK(erf_msg_get_alloc_count() == base);
    sm_step(SM_CMD_KEEP, SM_STATE_B);          // 処理7(Aとは別の処理関数)
    sm_step(SM_CMD_NUM, SM_STATE_B);           // テーブルの範囲外のコマンド → 破棄
    sm_step(SM_CMD_BACK, SM_STATE_STANDBY);    // 処理8

    static const uint8_t expected[] = {2, 1, 2, 4, 5, 6, 3, 7, 8};
    CHECK(sm_record.count == sizeof(expected));
    for (uint32_t i = 0; i < sizeof(expected) && i < sm_record.count; i++)
    {
        CHECK(sm_record.handlers[i] == expected[i]);
    }
    CHECK(sm_record.ptr_first_byte == 0x5A);
    erf_debug_task_stats_t after = stats_of(TASK_ID_SM);
    CHECK(after.discard_count == before.discard_count + 3);
    CHECK(after.send_fail_count == before.send_fail_count);
    end("state_table");
}

// ============================================================ 7. タイマ

/**
 * @brief   タイマの検査対象へコマンドを送る
 */
static void tmr_send(uint8_t cmd)
{
    CHECK(erf_msg_send(TASK_ID_TMR, cmd, ERF_MSG_TYPE_NONE, NULL, 0) == ERF_OK);
}

static void test_timers(void)
{
    begin("timers");
    erf_msg_t dummy = {0};

    // 生成できない条件
    CHECK(erf_timer_create(TASK_ID_DRIVER, DRIVER_CMD_REPLY, 0, false) == NULL);
    CHECK(erf_timer_create(TASK_ID_DRIVER, ERF_CMD_NONE, 10, false) == NULL);
    CHECK(erf_timer_create(TASK_ID_NUM, DRIVER_CMD_REPLY, 10, false) == NULL);
    CHECK(erf_timer_create(TASK_ID_DRIVER, DRIVER_CMD_REPLY, UINT32_MAX, false) == NULL);
    // 2時間。32bitの換算では桁あふれする長さだが、正しく生成できること(開始はしない)
    CHECK(erf_timer_create(TASK_ID_DRIVER, DRIVER_CMD_REPLY, 2 * 60 * 60 * 1000, false) != NULL);
    CHECK(erf_timer_start(NULL) == ERF_ERR_INVALID_ARG);
    CHECK(erf_timer_stop(NULL) == ERF_ERR_INVALID_ARG);
    CHECK(!erf_timer_is_current(NULL, &dummy));
    CHECK(erf_timer_get_retry_count(NULL) == 0);

    // 1回のみ : 50ms後に1回だけ届く
    tmr_send(TMR_CMD_RESET);
    tmr_send(TMR_CMD_RUN_ONESHOT);
    wait_ms(150);
    printf("  oneshot : current=%lu stale=%lu elapsed=%lums\n", (unsigned long)tmr_oneshot.current,
           (unsigned long)tmr_oneshot.stale, (unsigned long)tmr_oneshot.elapsed_ms);
    CHECK(tmr_oneshot.current == 1 && tmr_oneshot.stale == 0);
    CHECK(tmr_oneshot.elapsed_ms >= 48 && tmr_oneshot.elapsed_ms <= 65);
    CHECK(tmr_oneshot.retry_count == 0); // 遅れなく届いたので0

    // 周期 : 10msごとに届き、止めると届かなくなる
    tmr_send(TMR_CMD_RUN_RELOAD);
    wait_ms(105);
    tmr_send(TMR_CMD_STOP_RELOAD);
    wait_ms(30);
    uint32_t reload_count = tmr_reload.current;
    printf("  reload  : current=%lu stale=%lu\n", (unsigned long)reload_count, (unsigned long)tmr_reload.stale);
    CHECK(reload_count >= 8 && reload_count <= 11);
    CHECK(tmr_reload.stale <= 1);
    wait_ms(50);
    CHECK(tmr_reload.current == reload_count);

    // 古い満了 : 止めて開始し直した後に届く、止める前の満了は無視される
    tmr_send(TMR_CMD_RESET);
    tmr_send(TMR_CMD_STALE);
    wait_ms(150);
    printf("  stale   : current=%lu stale=%lu elapsed=%lums\n", (unsigned long)tmr_short.current,
           (unsigned long)tmr_short.stale, (unsigned long)tmr_short.elapsed_ms);
    CHECK(tmr_short.stale == 1 && tmr_short.current == 1);
    CHECK(tmr_short.elapsed_ms >= 19 && tmr_short.elapsed_ms <= 40);

    // 満杯時のやり直し : 1回のみのタイマの満了が、キュー満杯で送れなくても失われない
    tmr_send(TMR_CMD_RESET);
    wait_ms(SETTLE_MS);
    erf_debug_task_stats_t before = stats_of(TASK_ID_TMR);
    uint32_t block_ms = 80;
    tmr_send(TMR_CMD_RUN_SHORT);
    CHECK(erf_msg_send(TASK_ID_TMR, TMR_CMD_BLOCK, ERF_MSG_TYPE_U32, &block_ms, sizeof(block_ms)) == ERF_OK);
    wait_ms(5);
    for (uint32_t i = 0; i < before.queue_len; i++)
    {
        tmr_send(TMR_CMD_DUMMY); // キューを満杯にする
    }
    wait_ms(250);
    erf_debug_task_stats_t after = stats_of(TASK_ID_TMR);
    printf("  retry   : current=%lu stale=%lu elapsed=%lums send_fail=%lu retry_count=%lu\n",
           (unsigned long)tmr_short.current, (unsigned long)tmr_short.stale, (unsigned long)tmr_short.elapsed_ms,
           (unsigned long)(after.send_fail_count - before.send_fail_count), (unsigned long)tmr_short.retry_count);
    // 送り直した回数がアプリからわかること。送信失敗回数(このタスク宛ての失敗はタイマの分だけ)と一致する
    CHECK(tmr_short.retry_count >= 1);
    CHECK(tmr_short.retry_count == after.send_fail_count - before.send_fail_count);
    CHECK(after.send_fail_count > before.send_fail_count); // 満了時に満杯だったこと
    CHECK(tmr_short.current == 1 && tmr_short.stale == 0); // それでも1回だけ届くこと
    CHECK(tmr_short.elapsed_ms >= block_ms - 5 && tmr_short.elapsed_ms <= block_ms + 30);
    end("timers");
}

// ============================================================ 8. タスクの起動

/// 後から起動するタスクの記録
static volatile erf_err_t early_send_result = ERF_FAIL;
static volatile uint32_t late_value = 0;
static volatile uint32_t extra_b_value = 0;

static erf_state_t early_on_init(void)
{
    // まだ起動していない(同じテーブルで後ろにある)タスクへ、初期化の中から送る
    uint32_t value = 0xE1E1;
    early_send_result = erf_msg_send(TASK_ID_LATE, 1, ERF_MSG_TYPE_U32, &value, sizeof(value));
    return ERF_STATE_STANDBY;
}

static void ignore_message(erf_msg_t *msg)
{
}

static void late_on_message(erf_msg_t *msg)
{
    late_value = msg->value.u32;
}

static void extra_b_on_message(erf_msg_t *msg)
{
    extra_b_value = msg->value.u32;
}

static erf_state_t dummy_handler(erf_msg_t *msg)
{
    return ERF_STATE_KEEP;
}

/// 検査用の小さなテーブル
static const erf_state_handler_t small_table[3][2] = {{NULL, NULL}, {NULL, NULL}, {NULL, dummy_handler}};

static const erf_task_def_t early_def = {.id = TASK_ID_EARLY, .name = "early_task", .stack = 3072, .priority = 4, .core = 1,
                                         .queue_len = 4, .on_init = early_on_init, .on_message = ignore_message};
static const erf_task_def_t late_def = {.id = TASK_ID_LATE, .name = "late_task", .stack = 3072, .priority = 4, .core = 1,
                                        .queue_len = 4, .on_message = late_on_message};
static const erf_task_def_t extra_a_def = {.id = TASK_ID_EXTRA_A, .name = "extra_a", .stack = 3072, .priority = 4, .core = 1,
                                           .queue_len = 4, .on_message = ignore_message};
static const erf_task_def_t extra_b_def = {.id = TASK_ID_EXTRA_B, .name = "extra_b", .stack = 3072, .priority = 4, .core = 1,
                                           .queue_len = 4, .on_message = extra_b_on_message};
/// 確保できない大きさのスタックを指定して、タスクの生成を失敗させる
static const erf_task_def_t extra_b_huge_def = {.id = TASK_ID_EXTRA_B, .name = "extra_b", .stack = 0x7FFFFF00, .priority = 4,
                                                .core = 1, .queue_len = 4, .on_message = extra_b_on_message};

/// 不正な定義(いずれも未登録のIDを使い、狙ったエラーだけが出るようにする)
static const erf_task_def_t bad_id_def = {.id = ERF_TASK_MAX, .name = "bad", .stack = 3072, .priority = 4, .core = 1,
                                          .queue_len = 4, .on_message = ignore_message};
static const erf_task_def_t no_name_def = {.id = TASK_ID_EARLY, .name = NULL, .stack = 3072, .priority = 4, .core = 1,
                                           .queue_len = 4, .on_message = ignore_message};
static const erf_task_def_t no_queue_def = {.id = TASK_ID_EARLY, .name = "bad", .stack = 3072, .priority = 4, .core = 1,
                                            .queue_len = 0, .on_message = ignore_message};
static const erf_task_def_t neither_def = {.id = TASK_ID_EARLY, .name = "bad", .stack = 3072, .priority = 4, .core = 1,
                                           .queue_len = 4};
static const erf_task_def_t both_def = {.id = TASK_ID_EARLY, .name = "bad", .stack = 3072, .priority = 4, .core = 1,
                                        .queue_len = 4, .state_table = &small_table[0][0], .state_num = 3, .cmd_num = 2,
                                        .on_message = ignore_message};
static const erf_task_def_t short_table_def = {.id = TASK_ID_EARLY, .name = "bad", .stack = 3072, .priority = 4, .core = 1,
                                               .queue_len = 4, .state_table = &small_table[0][0], .state_num = 2, .cmd_num = 2};
static const erf_task_def_t short_table_both_def = {.id = TASK_ID_EARLY, .name = "bad", .stack = 3072, .priority = 4, .core = 1,
                                                    .queue_len = 4, .state_table = &small_table[0][0], .state_num = 2,
                                                    .cmd_num = 2, .on_message = ignore_message};
static const erf_task_def_t registered_id_def = {.id = TASK_ID_ECHO, .name = "bad", .stack = 3072, .priority = 4, .core = 1,
                                                 .queue_len = 4, .on_message = ignore_message};

/**
 * @brief   定義1つだけのテーブルで起動を試みる
 */
static erf_err_t start_one(const erf_task_def_t *def)
{
    const erf_task_def_t *const table[] = {def};
    return erf_task_start_all(table, 1);
}

static void test_start(void)
{
    begin("task start");

    // 定義の検査で弾かれること
    CHECK(erf_task_start_all(NULL, 1) == ERF_ERR_INVALID_ARG);
    CHECK(start_one(NULL) == ERF_ERR_INVALID_ARG);
    CHECK(start_one(&bad_id_def) == ERF_ERR_INVALID_ARG);
    CHECK(start_one(&no_name_def) == ERF_ERR_INVALID_ARG);
    CHECK(start_one(&no_queue_def) == ERF_ERR_INVALID_ARG);
    CHECK(start_one(&neither_def) == ERF_ERR_INVALID_ARG);
    CHECK(start_one(&both_def) == ERF_ERR_INVALID_ARG);
    CHECK(start_one(&short_table_def) == ERF_ERR_INVALID_ARG);
    CHECK(start_one(&short_table_both_def) == ERF_ERR_INVALID_ARG);
    CHECK(start_one(&registered_id_def) == ERF_ERR_INVALID_STATE);
    {
        const erf_task_def_t *const duplicated[] = {&early_def, &early_def};
        CHECK(erf_task_start_all(duplicated, 2) == ERF_ERR_INVALID_STATE);
    }
    // 弾かれた定義は何も登録されていないこと
    CHECK(erf_task_get_name(TASK_ID_EARLY) == NULL);
    CHECK(erf_task_get_name(TASK_ID_ECHO) != NULL && strcmp(erf_task_get_name(TASK_ID_ECHO), "echo_task") == 0);

    // 追加の起動。先に起動するタスクの初期化から、後で起動するタスクへ送っても失われない
    {
        const erf_task_def_t *const table[] = {&early_def, &late_def};
        CHECK(erf_task_start_all(table, 2) == ERF_OK);
        wait_ms(50);
        CHECK(early_send_result == ERF_OK);
        CHECK(late_value == 0xE1E1);
        CHECK(erf_task_get_state(TASK_ID_EARLY) == ERF_STATE_STANDBY);
    }

    // タスクの生成に失敗した場合 : 手前のタスクは起動済み、失敗したタスクは登録が取り消される
    {
        const erf_task_def_t *const table[] = {&extra_a_def, &extra_b_huge_def};
        uint32_t value = 7;
        CHECK(erf_task_start_all(table, 2) == ERF_ERR_NO_MEM);
        wait_ms(SETTLE_MS);
        CHECK(erf_task_get_name(TASK_ID_EXTRA_A) != NULL);
        CHECK(erf_task_get_name(TASK_ID_EXTRA_B) == NULL);
        CHECK(erf_msg_send(TASK_ID_EXTRA_B, 1, ERF_MSG_TYPE_U32, &value, sizeof(value)) == ERF_ERR_NOT_FOUND);
        // 起動済みのタスクをもう一度起動しようとするとエラー
        CHECK(start_one(&extra_a_def) == ERF_ERR_INVALID_STATE);
        // 失敗した分だけ、正しい定義でやり直せる
        CHECK(start_one(&extra_b_def) == ERF_OK);
        CHECK(erf_msg_send(TASK_ID_EXTRA_B, 1, ERF_MSG_TYPE_U32, &value, sizeof(value)) == ERF_OK);
        wait_ms(SETTLE_MS);
        CHECK(extra_b_value == 7);
    }
    end("task_start");
}

// ============================================================ 進行

/**
 * @brief   進行役の独自ループ
 * @param   arg : タスク定義(使わない)
 */
static void driver_entry(void *arg)
{
    // app_main の処理(フレームワーク外からの要求の検査)が終わるのを待つ
    wait_ms(300);

    test_identity();
    test_values();
    test_pointer();
    test_data_check();
    test_queue();
    test_errors();
    test_state_table();
    test_timers();
    test_start();

    begin("cleanup");
    wait_ms(100);
    erf_msg_t msg;
    while (erf_msg_receive(TASK_ID_DRIVER, &msg, 0))
    {
        stray_count++;
        erf_msg_free(&msg);
    }
    printf("  stray messages=%lu alloc outstanding=%ld\n", (unsigned long)stray_count, (long)erf_msg_get_alloc_count());
    CHECK(stray_count == 0);
    CHECK(erf_msg_get_alloc_count() == 0);
    CHECK(heap_caps_check_integrity_all(true));
    end("cleanup");

    erf_debug_print_tasks();
    printf("RESULT ALL : %s (fail=%d)\n", (fail_count == 0) ? "PASS" : "FAIL", fail_count);

    // タスクは終了してはいけないので、受信待ちを続ける
    while (true)
    {
        if (erf_msg_receive(TASK_ID_DRIVER, &msg, portMAX_DELAY))
        {
            erf_msg_free(&msg);
        }
    }
}

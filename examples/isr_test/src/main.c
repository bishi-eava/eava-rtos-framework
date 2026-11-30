/**
 * @file    main.c
 * @brief   eava RTOS Framework for ESP32 割り込みからのメッセージ送信の検証
 * @details 検証を順に実行し、項目ごとに "RESULT <名前> : PASS/FAIL" を出力する。約4分かかる。
 *
 *          構成
 *          - 受信タスク rx (コア1、優先度10)
 *          - 割り込み元0 (コア0)、割り込み元1 (コア1 = 受信タスクと同じコア)
 *          - 送信タスク tx0 (コア0)、tx1 (コア1)。タスクコンテキストから同じキューへ送る
 *          割り込み周期は tick(1ms) と割り切れない値にして、タスクの送信との重なり方を毎回変える。
 *
 * @date    2026-11-12
 *          Copyright (c) 2026 eava,LLC.
 */

#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_heap_caps.h"

#include "erf.h"
#include "isr_test.h"

/// 高頻度送信の時間 [ms]
#define LONG_RUN_MS 60000
/// 送信を止めてから、受信側が処理し終えるのを待つ時間 [ms]
#define SETTLE_MS 500
/// 高頻度の割り込み周期 [us] (約10kHz。tickと割り切れず、互いにも割り切れない値)
#define PERIOD_FAST0_US 97
#define PERIOD_FAST1_US 101
/// 4系統を同時に流すときの割り込み周期 [us] (約5kHz)。
/// コア1には受信タスク・割り込み元1・送信タスク1が同居するので、アイドルタスクが動ける負荷に抑える
/// (約10kHzにすると、コア1のアイドルタスクが動けずタスクWDTが発動した)
#define PERIOD_MIX0_US 197
#define PERIOD_MIX1_US 211
/// 低頻度の割り込み周期 [us] (約1kHz)
#define PERIOD_SLOW_US 997
/// 遅延測定の割り込み周期 [us] (約100Hz)
#define PERIOD_LATENCY_US 9973

/// ログ表示タグ
static const char *logtag = "isr_test";

/// タスク登録テーブル
static const erf_task_def_t *const app_tasks[] =
{
    &rx_task_def,
    &tx0_task_def,
    &tx1_task_def,
};

/// 後から登録するタスクのテーブル
static const erf_task_def_t *const late_tasks[] =
{
    &late_task_def,
};

/// 不合格の項目数
static int fail_count = 0;

/// 検証の準備(受信側への設定送信など)に失敗した回数。項目ごとに0へ戻す
static int setup_errors = 0;

/** @name 補助関数 */
// @{
/**
 * @brief   結果出力
 * @details 準備に失敗していた場合は、条件が成り立っていないので不合格とする。
 */
static void report(const char *name, bool pass)
{
    if (setup_errors > 0)
    {
        printf("  setup errors=%d\n", setup_errors);
        pass = false;
    }
    printf("RESULT %-22s : %s\n", name, pass ? "PASS" : "FAIL");
    if (!pass)
    {
        fail_count++;
    }
    setup_errors = 0;
}

/**
 * @brief   準備用の送信(失敗を数える)
 */
static void setup_send(erf_task_id_t to, uint8_t cmd, erf_msg_type_t type, const void *value, size_t length)
{
    if (erf_msg_send(to, cmd, type, value, length) != ERF_OK)
    {
        setup_errors++;
    }
}

/**
 * @brief   受信側の準備
 * @param   delay_ms : 受信処理1回あたりの待ち [ms]
 */
static void prepare(uint8_t delay_ms)
{
    setup_send(TASK_ID_RX, RX_CMD_SET_DELAY, ERF_MSG_TYPE_U8, &delay_ms, sizeof(delay_ms));
    setup_send(TASK_ID_RX, RX_CMD_RESET, ERF_MSG_TYPE_NONE, NULL, 0);
    vTaskDelay(pdMS_TO_TICKS(100));
}

/**
 * @brief   送信タスクの開始・停止
 */
static void tx_control(uint8_t cmd)
{
    setup_send(TASK_ID_TX0, cmd, ERF_MSG_TYPE_NONE, NULL, 0);
    setup_send(TASK_ID_TX1, cmd, ERF_MSG_TYPE_NONE, NULL, 0);
}

/**
 * @brief   受信タスクの統計値取得
 */
static erf_debug_task_stats_t rx_task_stats(void)
{
    erf_debug_task_stats_t stats = {0};
    if (erf_debug_get_task_stats(TASK_ID_RX, &stats) != ERF_OK)
    {
        setup_errors++;
    }
    return stats;
}

/**
 * @brief   件数が想定の範囲内か
 * @param   actual : 実際の件数
 * @param   expected : 想定の件数
 * @param   percent : 許容する差 [%]
 */
static bool near(uint32_t actual, uint32_t expected, uint32_t percent)
{
    uint32_t margin = expected / 100 * percent + 2;
    return actual + margin >= expected && actual <= expected + margin;
}

/**
 * @brief   連番の集計の突き合わせ
 * @details 送った数・成功数・失敗数・受信数・抜けた数が、過不足なく一致すること。
 *          抜け(途中の抜け + 末尾の未着)は、送信失敗の数とちょうど同じでなければならない。
 */
static bool match_sequence(const char *name, uint32_t attempts, uint32_t ok, uint32_t queue_full, uint32_t other,
                           seq_stats_t rx)
{
    uint32_t lost = rx.gaps + (attempts - rx.expected);
    printf("  %-5s: attempts=%lu ok=%lu queue_full=%lu other=%lu | received=%lu lost=%lu order_err=%lu format_err=%lu\n",
           name, (unsigned long)attempts, (unsigned long)ok, (unsigned long)queue_full, (unsigned long)other,
           (unsigned long)rx.received, (unsigned long)lost, (unsigned long)rx.order_errors, (unsigned long)rx.format_errors);
    return attempts > 0
           && ok + queue_full == attempts
           && other == 0
           && rx.received == ok
           && lost == queue_full
           && rx.order_errors == 0
           && rx.format_errors == 0;
}

/**
 * @brief   割り込み元の連番の判定
 * @param   source : 割り込み元の番号
 * @param   expected_attempts : 想定の送信回数(0なら件数を判定しない)
 */
static bool check_isr(int source, uint32_t expected_attempts)
{
    isr_stats_t isr = isr_stats[source];
    bool pass = match_sequence((source == 0) ? "isr0" : "isr1", isr.attempts, isr.ok, isr.queue_full,
                               isr.other_errors + isr.not_found, rx_stats.isr[source]);
    if (isr.context_errors != 0)
    {
        printf("  context errors=%lu\n", (unsigned long)isr.context_errors);
        pass = false;
    }
    if (expected_attempts > 0 && !near(isr.attempts, expected_attempts, 1))
    {
        // 割り込みの取りこぼしや遅れ
        printf("  attempts out of range : expected about %lu\n", (unsigned long)expected_attempts);
        pass = false;
    }
    return pass;
}

/**
 * @brief   送信タスクの連番の判定
 */
static bool check_task(int index, uint32_t expected_attempts)
{
    tx_stats_t tx = tx_stats[index];
    bool pass = match_sequence((index == 0) ? "tx0" : "tx1", tx.attempts, tx.ok, tx.queue_full, tx.other_errors,
                               rx_stats.task[index]);
    if (expected_attempts > 0 && !near(tx.attempts, expected_attempts, 5))
    {
        printf("  attempts out of range : expected about %lu\n", (unsigned long)expected_attempts);
        pass = false;
    }
    return pass;
}

/**
 * @brief   遅延測定
 * @param   source : 割り込み元の番号
 * @param   yield : 割り込み終了時にタスクを切り替えるか
 * @param   max_us : 測定した最大値の格納先
 * @return  平均 [us]。測定できなければ UINT32_MAX
 */
static uint32_t measure_latency(int source, bool yield, uint32_t *max_us)
{
    prepare(0);
    isr_source_start(source, PERIOD_LATENCY_US, ISR_MODE_TIME, yield);
    vTaskDelay(pdMS_TO_TICKS(3000));
    isr_source_stop(source);
    vTaskDelay(pdMS_TO_TICKS(SETTLE_MS));

    rx_stats_t rx = rx_stats;
    uint32_t avg = (rx.latency_count > 0) ? (uint32_t)(rx.latency_sum / rx.latency_count) : 0;
    printf("  isr%d yield=%d : count=%lu min=%lu avg=%lu max=%lu [us]\n", source, (int)yield,
           (unsigned long)rx.latency_count, (unsigned long)rx.latency_min, (unsigned long)avg, (unsigned long)rx.latency_max);
    *max_us = rx.latency_max;
    return (rx.latency_count > 200) ? avg : UINT32_MAX;
}
// @}

/**
 * @brief   メイン関数
 */
void app_main(void)
{
    ESP_LOGI(logtag, "Boot up the erf isr test ...");
    // 満杯の検証で警告が大量に出るため、フレームワークの送信失敗ログは止める
    esp_log_level_set("erf_msg", ESP_LOG_NONE);

    if (erf_task_start_all(app_tasks, sizeof(app_tasks) / sizeof(app_tasks[0])) != ERF_OK)
    {
        ESP_LOGE(logtag, "task start failed");
        abort();
    }
    vTaskDelay(pdMS_TO_TICKS(500));

    // ----- 1. 基本動作 : 受信タスクと同じコアの割り込みから 約1kHz、5秒
    printf("TEST basic (isr1 %dus, 5s)\n", PERIOD_SLOW_US);
    prepare(0);
    isr_source_start(1, PERIOD_SLOW_US, ISR_MODE_SEQ, true);
    vTaskDelay(pdMS_TO_TICKS(5000));
    isr_source_stop(1);
    vTaskDelay(pdMS_TO_TICKS(SETTLE_MS));
    report("basic", check_isr(1, 5000 * 1000 / PERIOD_SLOW_US) && isr_stats[1].queue_full == 0);

    // ----- 2. 高い頻度 : 同じコアの割り込みから 約10kHz
    printf("TEST high rate (isr1 %dus, %ds)\n", PERIOD_FAST1_US, LONG_RUN_MS / 1000);
    prepare(0);
    isr_source_start(1, PERIOD_FAST1_US, ISR_MODE_SEQ, true);
    vTaskDelay(pdMS_TO_TICKS(LONG_RUN_MS));
    isr_source_stop(1);
    vTaskDelay(pdMS_TO_TICKS(SETTLE_MS));
    report("high_rate", check_isr(1, (uint32_t)LONG_RUN_MS * 1000 / PERIOD_FAST1_US) && isr_stats[1].queue_full == 0);

    // ----- 3. 別コアの割り込み : コア0の割り込みからコア1の受信タスクへ 約10kHz
    printf("TEST cross core (isr0 %dus, 20s)\n", PERIOD_FAST0_US);
    prepare(0);
    isr_source_start(0, PERIOD_FAST0_US, ISR_MODE_SEQ, true);
    vTaskDelay(pdMS_TO_TICKS(20000));
    isr_source_stop(0);
    vTaskDelay(pdMS_TO_TICKS(SETTLE_MS));
    report("cross_core", check_isr(0, 20000u * 1000 / PERIOD_FAST0_US) && isr_stats[0].queue_full == 0);

    // ----- 4. 同時送信 : 両コアの割り込み + 両コアのタスクから、同じキューへ
    printf("TEST concurrent (isr0 + isr1 + tx0 + tx1, %ds)\n", LONG_RUN_MS / 1000);
    prepare(0);
    {
        erf_debug_task_stats_t before = rx_task_stats();
        tx_control(TX_CMD_START);
        isr_source_start(0, PERIOD_MIX0_US, ISR_MODE_SEQ, true);
        isr_source_start(1, PERIOD_MIX1_US, ISR_MODE_SEQ, true);
        vTaskDelay(pdMS_TO_TICKS(LONG_RUN_MS));
        isr_source_stop(0);
        isr_source_stop(1);
        tx_control(TX_CMD_STOP);
        vTaskDelay(pdMS_TO_TICKS(SETTLE_MS));
        erf_debug_task_stats_t after = rx_task_stats();

        bool pass = check_isr(0, (uint32_t)LONG_RUN_MS * 1000 / PERIOD_MIX0_US);
        pass = check_isr(1, (uint32_t)LONG_RUN_MS * 1000 / PERIOD_MIX1_US) && pass;
        pass = check_task(0, LONG_RUN_MS / TX_INTERVAL_MS * TX_BURST) && pass;
        pass = check_task(1, LONG_RUN_MS / TX_INTERVAL_MS * TX_BURST) && pass;
        // 受信が追いつく条件なので、失敗は1件もないこと
        uint32_t fails = isr_stats[0].queue_full + isr_stats[1].queue_full + tx_stats[0].queue_full + tx_stats[1].queue_full;
        printf("  send_fail(framework)=%lu fails(counted)=%lu queue_max=%lu\n",
               (unsigned long)(after.send_fail_count - before.send_fail_count), (unsigned long)fails, (unsigned long)after.queue_max);
        report("concurrent", pass && fails == 0 && after.send_fail_count == before.send_fail_count);
    }

    // ----- 5. 失敗の競合 : 受信を遅くして、両コアの割り込み + 両コアのタスクから送る
    //          送信失敗回数の集計(割り込みとタスクの両方から書き換わる)が、数えた失敗数とちょうど一致すること
    printf("TEST contended fail (rx 2ms/msg, isr0 + isr1 + tx0 + tx1, 10s)\n");
    prepare(2);
    {
        erf_debug_task_stats_t before = rx_task_stats();
        tx_control(TX_CMD_START);
        isr_source_start(0, PERIOD_MIX0_US, ISR_MODE_SEQ, true);
        isr_source_start(1, PERIOD_MIX1_US, ISR_MODE_SEQ, true);
        vTaskDelay(pdMS_TO_TICKS(10000));
        isr_source_stop(0);
        isr_source_stop(1);
        tx_control(TX_CMD_STOP);
        vTaskDelay(pdMS_TO_TICKS(SETTLE_MS));
        erf_debug_task_stats_t after = rx_task_stats();

        bool pass = check_isr(0, 10000u * 1000 / PERIOD_MIX0_US);
        pass = check_isr(1, 10000u * 1000 / PERIOD_MIX1_US) && pass;
        pass = check_task(0, 0) && pass;
        pass = check_task(1, 0) && pass;
        uint32_t fails = isr_stats[0].queue_full + isr_stats[1].queue_full + tx_stats[0].queue_full + tx_stats[1].queue_full;
        uint32_t recorded = after.send_fail_count - before.send_fail_count;
        printf("  send_fail(framework)=%lu fails(counted)=%lu queue_max=%lu/%lu\n",
               (unsigned long)recorded, (unsigned long)fails, (unsigned long)after.queue_max, (unsigned long)after.queue_len);
        // 4つの送信元すべてで失敗が起きていること(起きていなければ競合を試せていない)
        bool all_failed = isr_stats[0].queue_full > 0 && isr_stats[1].queue_full > 0
                          && tx_stats[0].queue_full > 0 && tx_stats[1].queue_full > 0;
        report("contended_fail", pass && all_failed && recorded == fails && after.queue_max == after.queue_len);
    }

    // ----- 6. すぐ届くか : 割り込みの中で読んだ時刻から、処理関数に入るまでの時間(割り込みに入るまでの時間は含まない)
    printf("TEST latency (%dus, 3s each)\n", PERIOD_LATENCY_US);
    {
        uint32_t max_yield = 0;
        uint32_t max_no_yield = 0;
        uint32_t max_cross = 0;
        // 同じコア : 切り替えを指示すればすぐ届き、指示しなければ次のtickまで待つ
        uint32_t avg_yield = measure_latency(1, true, &max_yield);
        uint32_t avg_no_yield = measure_latency(1, false, &max_no_yield);
        // 別コア : 切り替えを指示しなくても、相手のコアへ切り替えが要求される
        uint32_t avg_cross = measure_latency(0, false, &max_cross);
        report("latency_same_core", avg_yield < 200 && max_yield < 1000
                                    && avg_no_yield != UINT32_MAX && avg_no_yield > avg_yield + 100);
        report("latency_cross_core", avg_cross < 200 && max_cross < 1000);
    }

    // ----- 7. データ型 : データなし・U8・U16・U32 を1回の割り込みで続けて送る(woken は NULL)
    printf("TEST value types (isr1 %dus, 2s)\n", PERIOD_SLOW_US);
    prepare(0);
    isr_source_start(1, PERIOD_SLOW_US, ISR_MODE_TYPES, true);
    vTaskDelay(pdMS_TO_TICKS(2000));
    isr_source_stop(1);
    vTaskDelay(pdMS_TO_TICKS(SETTLE_MS));
    printf("  attempts=%lu ok=%lu queue_full=%lu other=%lu | types_ok=%lu types_err=%lu\n",
           (unsigned long)isr_stats[1].attempts, (unsigned long)isr_stats[1].ok, (unsigned long)isr_stats[1].queue_full,
           (unsigned long)isr_stats[1].other_errors, (unsigned long)rx_stats.types_ok, (unsigned long)rx_stats.types_errors);
    report("value_types", near(isr_stats[1].attempts, 4 * (2000u * 1000 / PERIOD_SLOW_US), 1)
                          && isr_stats[1].ok == isr_stats[1].attempts
                          && rx_stats.types_ok == isr_stats[1].ok
                          && rx_stats.types_errors == 0
                          && isr_stats[1].context_errors == 0);

    // ----- 8. 異常な引数・誤った関数 : 送られずにエラーが返ること
    printf("TEST bad arguments\n");
    prepare(0);
    {
        erf_debug_task_stats_t before = rx_task_stats();
        isr_source_start(1, PERIOD_SLOW_US, ISR_MODE_BAD_ARGS, true);
        vTaskDelay(pdMS_TO_TICKS(100));
        isr_source_stop(1);
        // 割り込み用の送信関数をタスクから呼ぶ誤用
        erf_err_t from_task = erf_msg_send_from_isr(TASK_ID_RX, RX_CMD_ISR0_SEQ, ERF_MSG_TYPE_NONE, NULL, 0, NULL);
        vTaskDelay(pdMS_TO_TICKS(SETTLE_MS));
        erf_debug_task_stats_t after = rx_task_stats();
        isr_stats_t isr = isr_stats[1];
        printf("  ptr=%d cmd0=%d dest=%d range=%d length=%d null=%d task_api_in_isr=%d isr_api_in_task=%d\n",
               (int)isr.bad_ptr, (int)isr.bad_cmd, (int)isr.bad_dest, (int)isr.bad_range, (int)isr.bad_length,
               (int)isr.bad_null, (int)isr.bad_task_api, (int)from_task);
        printf("  received=%lu format_err=%lu discard=%lu send_fail=%lu\n",
               (unsigned long)rx_stats.isr[0].received, (unsigned long)rx_stats.isr[0].format_errors,
               (unsigned long)(after.discard_count - before.discard_count),
               (unsigned long)(after.send_fail_count - before.send_fail_count));
        report("bad_arguments", isr.attempts > 0
                                && isr.bad_ptr == ERF_ERR_INVALID_ARG
                                && isr.bad_cmd == ERF_ERR_INVALID_ARG
                                && isr.bad_dest == ERF_ERR_NOT_FOUND
                                && isr.bad_range == ERF_ERR_NOT_FOUND
                                && isr.bad_length == ERF_ERR_INVALID_ARG
                                && isr.bad_null == ERF_ERR_INVALID_ARG
                                && isr.bad_task_api == ERF_ERR_INVALID_STATE
                                && from_task == ERF_ERR_INVALID_STATE
                                && rx_stats.isr[0].received == 0 && rx_stats.isr[0].format_errors == 0
                                && after.discard_count == before.discard_count
                                && after.send_fail_count == before.send_fail_count);
    }

    // ----- 9. 登録中の送信 : 割り込みが送り続けている最中に、送り先のタスクを登録する
    //          登録前は「未登録」で返り、登録後は届く。作りかけの登録情報を使わないこと
    printf("TEST late registration (isr0 %dus)\n", PERIOD_FAST0_US);
    {
        isr_source_start(0, PERIOD_FAST0_US, ISR_MODE_LATE, true);
        vTaskDelay(pdMS_TO_TICKS(200));
        erf_err_t err = erf_task_start_all(late_tasks, sizeof(late_tasks) / sizeof(late_tasks[0]));
        vTaskDelay(pdMS_TO_TICKS(500));
        isr_source_stop(0);
        vTaskDelay(pdMS_TO_TICKS(SETTLE_MS));
        isr_stats_t isr = isr_stats[0];
        printf("  start=%d attempts=%lu not_found=%lu ok=%lu queue_full=%lu other=%lu | received=%lu\n", (int)err,
               (unsigned long)isr.attempts, (unsigned long)isr.not_found, (unsigned long)isr.ok,
               (unsigned long)isr.queue_full, (unsigned long)isr.other_errors, (unsigned long)late_received);
        report("late_registration", err == ERF_OK
                                    && isr.not_found > 0 && isr.ok > 0
                                    && isr.not_found + isr.ok + isr.queue_full == isr.attempts
                                    && isr.other_errors == 0 && isr.context_errors == 0
                                    && late_received == isr.ok);
    }

    // ----- 後始末の確認(ヒープ破壊がないこと)
    report("heap_integrity", heap_caps_check_integrity_all(true));

    erf_debug_print_tasks();
    printf("RESULT ALL : %s (fail=%d)\n", (fail_count == 0) ? "PASS" : "FAIL", fail_count);

    while (true)
    {
        vTaskDelay(pdMS_TO_TICKS(10000));
    }
}

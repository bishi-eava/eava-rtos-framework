/**
 * @file    isr_test.h
 * @brief   割り込みからのメッセージ送信の検証 共通定義
 * @details 検証の進行役(main.c)が結果を読むため、各タスクの集計値を公開している。
 *          これは検証用の近道であり、通常のアプリではタスクの変数を外から読まないこと。
 *          集計値は、送信を止めて受信側が処理し終えてから読む。
 *
 * @date    2026-11-12
 *          Copyright (c) 2026 eava,LLC.
 */
#ifndef __ISR_TEST_H__
#define __ISR_TEST_H__

#include "erf.h"

/// 割り込み元・送信タスクの数(コアごとに1つ)
#define SOURCE_NUM 2

/// 送信タスクの送信周期 [ms]
#define TX_INTERVAL_MS 1
/// 送信タスクの1周期あたりの送信数
#define TX_BURST 5

/// タスクID
typedef enum
{
    /// 受信タスク(コア1。割り込みと送信タスクからのメッセージを検査する)
    TASK_ID_RX = 0,
    /// 送信タスク0(コア0。タスクコンテキストから受信タスクへ送る)
    TASK_ID_TX0,
    /// 送信タスク1(コア1。受信タスクと同じコアから送る)
    TASK_ID_TX1,
    /// 後から登録するタスク(登録中の送信の検証用)
    TASK_ID_LATE,
    /// タスク数
    TASK_ID_NUM
} app_task_id_t;

/// 受信タスク コマンド
typedef enum
{
    /// 無効(0)
    RX_CMD_NONE = ERF_CMD_NONE,
    /// 割り込み元0・1からの連番。データ : U32 x 1
    RX_CMD_ISR0_SEQ,
    RX_CMD_ISR1_SEQ,
    /// 送信タスク0・1からの連番。データ : U32 x 1
    RX_CMD_TASK0_SEQ,
    RX_CMD_TASK1_SEQ,
    /// 割り込みからの時刻。データ : U32 x 1 (送信時刻 [us] の下位32bit)
    RX_CMD_ISR_TIME,
    /// 割り込みからの各種データ型。データ : 種別ごとの決まった値
    RX_CMD_ISR_TYPES,
    /// 集計の初期化。データ : なし
    RX_CMD_RESET,
    /// 受信処理をわざと遅くする。データ : U8 x 1 (1メッセージあたりの待ち [ms]、0で解除)
    RX_CMD_SET_DELAY,
} rx_cmd_t;

/// 送信タスク コマンド
typedef enum
{
    /// 無効(0)
    TX_CMD_NONE = ERF_CMD_NONE,
    /// 送信周期(自タスク用)
    TX_CMD_TICK,
    /// 送信開始。データ : なし
    TX_CMD_START,
    /// 送信停止。データ : なし
    TX_CMD_STOP,
} tx_cmd_t;

/// 後から登録するタスク コマンド
typedef enum
{
    /// 無効(0)
    LATE_CMD_NONE = ERF_CMD_NONE,
    /// 割り込みからの通知。データ : なし
    LATE_CMD_PING,
} late_cmd_t;

/// 連番の受信集計
typedef struct
{
    /// 受信数
    uint32_t received;
    /// 次に来るはずの番号
    uint32_t expected;
    /// 抜けた番号の数
    uint32_t gaps;
    /// 順序の異常(番号が戻った、重複した)
    uint32_t order_errors;
    /// 形式の異常(src・種別・長さが想定と違う)
    uint32_t format_errors;
} seq_stats_t;

/// 受信タスクの集計
typedef struct
{
    /// 割り込み元ごとの連番
    seq_stats_t isr[SOURCE_NUM];
    /// 送信タスクごとの連番
    seq_stats_t task[SOURCE_NUM];
    /// 遅延の測定数
    uint32_t latency_count;
    /// 遅延の最小 [us]
    uint32_t latency_min;
    /// 遅延の最大 [us]
    uint32_t latency_max;
    /// 遅延の合計 [us]
    uint64_t latency_sum;
    /// 各種データ型の受信数(内容が正しかったもの)
    uint32_t types_ok;
    /// 各種データ型の内容異常
    uint32_t types_errors;
} rx_stats_t;

/// 割り込み側の動作
typedef enum
{
    /// 連番を送る
    ISR_MODE_SEQ = 0,
    /// 時刻を送る(遅延測定)
    ISR_MODE_TIME,
    /// データなし・U8・U16・U32 を順に送る(woken は NULL)
    ISR_MODE_TYPES,
    /// 異常な引数や誤った関数で呼び、戻り値を記録する
    ISR_MODE_BAD_ARGS,
    /// 後から登録するタスクへ送る
    ISR_MODE_LATE,
} isr_mode_t;

/// 割り込み側の集計(割り込み元ごと)
typedef struct
{
    /// 送信を試みた数(= 次の連番)
    uint32_t attempts;
    /// 送信成功数
    uint32_t ok;
    /// キュー満杯による失敗数
    uint32_t queue_full;
    /// 送り先未登録による失敗数
    uint32_t not_found;
    /// その他の失敗数
    uint32_t other_errors;
    /// 想定と違うコアで動いた、または割り込みコンテキストでなかった回数
    uint32_t context_errors;
    /// ISR_MODE_BAD_ARGS の戻り値
    erf_err_t bad_ptr, bad_cmd, bad_dest, bad_range, bad_length, bad_null, bad_task_api;
} isr_stats_t;

/// 送信タスクの集計(送信タスクごと)
typedef struct
{
    /// 送信を試みた数(= 次の連番)
    uint32_t attempts;
    /// 送信成功数
    uint32_t ok;
    /// キュー満杯による失敗数
    uint32_t queue_full;
    /// その他の失敗数
    uint32_t other_errors;
} tx_stats_t;

/// タスク定義
extern const erf_task_def_t rx_task_def;
extern const erf_task_def_t tx0_task_def;
extern const erf_task_def_t tx1_task_def;
extern const erf_task_def_t late_task_def;

/// 受信タスクの集計
extern volatile rx_stats_t rx_stats;
/// 割り込み側の集計
extern volatile isr_stats_t isr_stats[SOURCE_NUM];
/// 送信タスクの集計
extern volatile tx_stats_t tx_stats[SOURCE_NUM];
/// 後から登録するタスクの受信数
extern volatile uint32_t late_received;

/**
 * @brief   割り込み元の生成
 * @details 呼び出したタスクのコアに割り込みが割り当てられる。各コアのタスクの初期化から呼ぶ。
 * @param   source : 割り込み元の番号(= 割り当てたいコア番号)
 */
void isr_source_create(int source);

/**
 * @brief   割り込み送信の開始
 * @param   source : 割り込み元の番号
 * @param   period_us : 割り込み周期 [us]
 * @param   mode : 割り込み側の動作
 * @param   yield : true 送信で高優先度タスクが起きたら割り込み終了時に切り替える / false 切り替えない
 */
void isr_source_start(int source, uint32_t period_us, isr_mode_t mode, bool yield);

/**
 * @brief   割り込み送信の停止
 */
void isr_source_stop(int source);

#endif // __ISR_TEST_H__

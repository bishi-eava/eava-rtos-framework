/**
 * @file    selftest.h
 * @brief   自己診断 共通定義
 * @details 進行役(driver)が結果を読むため、各タスクの記録を公開している。
 *          これは検証用の近道であり、通常のアプリではタスクの変数を外から読まないこと。
 *          記録は、相手のタスクが処理し終えるのを待ってから読む。
 *
 * @date    2026-11-12
 *          Copyright (c) 2026 eava,LLC.
 */
#ifndef __SELFTEST_H__
#define __SELFTEST_H__

#include "erf.h"

/// タスクID
typedef enum
{
    /// 進行役(コア0、独自ループ)
    TASK_ID_DRIVER = 0,
    /// 折り返し役(コア1、on_message)
    TASK_ID_ECHO,
    /// 状態遷移テーブルの検査対象(コア1)
    TASK_ID_SM,
    /// タイマの検査対象(コア1、on_message、キュー長4)
    TASK_ID_TMR,
    /// 後から起動するタスク : 初期化中に LATE へ送る
    TASK_ID_EARLY,
    /// 後から起動するタスク : EARLY より後に起動され、EARLY からのメッセージを受け取る
    TASK_ID_LATE,
    /// 起動失敗の検査用 : 正常に起動する
    TASK_ID_EXTRA_A,
    /// 起動失敗の検査用 : 1回目は生成に失敗し、2回目に起動する
    TASK_ID_EXTRA_B,
    /// タスク数(未登録のIDとしても使う)
    TASK_ID_NUM
} app_task_id_t;

/// 進行役 コマンド
typedef enum
{
    DRIVER_CMD_NONE = ERF_CMD_NONE,
    /// 折り返し役からの応答
    DRIVER_CMD_REPLY,
} driver_cmd_t;

/// 折り返し役 コマンド
typedef enum
{
    ECHO_CMD_NONE = ERF_CMD_NONE,
    /// 受け取った値をそのまま応答する。データ : 任意の値型
    ECHO_CMD_VALUE,
    /// 受け取った領域を引き取り、先頭バイトを反転して、同じ領域で応答する。データ : PTR
    ECHO_CMD_PTR,
    /// 指定時間だけ処理を止める(キューを溜めるため)。データ : U32 x 1 [ms]
    ECHO_CMD_PAUSE,
    /// 値を受信順に記録する。データ : U32 x 1
    ECHO_CMD_RECORD,
    /// 領域を受け取って数えるだけ(解放はフレームワークに任せる)。データ : PTR
    ECHO_CMD_SINK,
    /// 記録の初期化。データ : なし
    ECHO_CMD_RESET,
} echo_cmd_t;

/// 状態遷移の検査対象 コマンド(列数がステータス数と違うテーブルにする)
typedef enum
{
    SM_CMD_NONE = ERF_CMD_NONE,
    SM_CMD_GO_A,
    SM_CMD_GO_B,
    SM_CMD_KEEP,
    /// 範囲外のステータスを返す
    SM_CMD_BAD_STATE,
    /// ステータス0(無効)を返す
    SM_CMD_ZERO_STATE,
    /// 領域を受け取る。データ : PTR
    SM_CMD_PTR,
    SM_CMD_BACK,
    SM_CMD_NUM
} sm_cmd_t;

/// 状態遷移の検査対象 ステータス
typedef enum
{
    SM_STATE_INVALID = ERF_STATE_INVALID,
    SM_STATE_INIT = ERF_STATE_INIT,
    SM_STATE_STANDBY = ERF_STATE_STANDBY,
    SM_STATE_A = ERF_STATE_USER,
    SM_STATE_B,
    SM_STATE_NUM
} sm_state_t;

/// タイマの検査対象 コマンド
typedef enum
{
    TMR_CMD_NONE = ERF_CMD_NONE,
    /// 1回のみのタイマ(50ms)の満了
    TMR_CMD_ONESHOT_FIRE,
    /// 周期タイマ(10ms)の満了
    TMR_CMD_RELOAD_FIRE,
    /// 1回のみのタイマ(20ms)の満了
    TMR_CMD_SHORT_FIRE,
    /// 1回のみのタイマ(50ms)を開始する
    TMR_CMD_RUN_ONESHOT,
    /// 周期タイマを開始する / 止める
    TMR_CMD_RUN_RELOAD,
    TMR_CMD_STOP_RELOAD,
    /// 1回のみのタイマ(20ms)を開始する
    TMR_CMD_RUN_SHORT,
    /// 古い満了を作る : 20msタイマを開始 → 満了がキューに入るまで待つ → 止めて開始し直す
    TMR_CMD_STALE,
    /// 指定時間だけ処理を止める。データ : U32 x 1 [ms]
    TMR_CMD_BLOCK,
    /// 何もしない(キューを埋めるため)
    TMR_CMD_DUMMY,
    /// 記録の初期化
    TMR_CMD_RESET,
} tmr_cmd_t;

/// 記録できる件数
#define RECORD_MAX 32

/// 折り返し役の記録
typedef struct
{
    /// ECHO_CMD_RECORD で受け取った値(受信順)
    uint32_t values[RECORD_MAX];
    /// 件数
    uint32_t count;
    /// ECHO_CMD_SINK の受信数
    uint32_t sink_count;
} echo_record_t;

/// 状態遷移の検査対象の記録
typedef struct
{
    /// 呼ばれた処理関数の番号(呼ばれた順)
    uint8_t handlers[RECORD_MAX];
    /// 件数
    uint32_t count;
    /// SM_CMD_PTR で受け取った領域の先頭バイト
    uint8_t ptr_first_byte;
} sm_record_t;

/// タイマの検査対象の記録(タイマごと)
typedef struct
{
    /// 現在の動作による満了の数
    uint32_t current;
    /// 古い満了(erf_timer_is_current() が false)の数
    uint32_t stale;
    /// 最後に開始してから、現在の満了を受け取るまでの時間 [ms]
    uint32_t elapsed_ms;
    /// 現在の満了を受け取ったときの erf_timer_get_retry_count() の値
    uint32_t retry_count;
} tmr_record_t;

/// タスク定義
extern const erf_task_def_t driver_task_def;
extern const erf_task_def_t echo_task_def;
extern const erf_task_def_t sm_task_def;
extern const erf_task_def_t tmr_task_def;

/// 記録
extern volatile echo_record_t echo_record;
extern volatile sm_record_t sm_record;
extern volatile tmr_record_t tmr_oneshot, tmr_reload, tmr_short;

/// app_main(フレームワーク外のタスク)から応答付きで要求したときの戻り値
extern erf_err_t main_request_result;
extern erf_err_t main_request_ptr_result;

#endif // __SELFTEST_H__

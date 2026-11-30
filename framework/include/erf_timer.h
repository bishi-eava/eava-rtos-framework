/**
 * @file    erf_timer.h
 * @brief   自タスク宛タイマ
 * @details 満了時に指定タスクへコマンドを送るだけのFreeRTOSソフトウェアタイマ。
 *          周期処理もメッセージの順序に組み込まれる。
 *
 *          満了メッセージは「送られた時点」でキューに並ぶ。そのため、タイマを止めたり開始し直したりした後に、
 *          それより前の満了がキューに残っていて届くことがある。応答待ちのタイムアウトのように、
 *          古い満了を取り違えると困る使い方では、処理関数の先頭で erf_timer_is_current() を確認すること。
 *
 * @date    2026-10-28
 *          Copyright (c) 2026 eava,LLC.
 */
#ifndef __ERF_TIMER_H__
#define __ERF_TIMER_H__

#include "erf_msg.h"

#ifdef __cplusplus
extern "C"
{
#endif

/// タイマハンドル(中身は非公開。FreeRTOSのタイマ関数へ直接渡さないこと)
typedef struct erf_timer *erf_timer_t;

/**
 * @brief   タイマ生成
 * @details 満了時に owner へ cmd (src=owner) を送るタイマを生成する。生成直後は停止状態。
 *          満了メッセージのデータは U32 x 1 で、erf_timer_is_current()が使う開始番号が入る。
 *          生成したタイマは削除できない(タスクの初期化で必要な数だけ生成して使い続ける)。
 *          複数の待ちを同時に計るなら、待ちの数だけタイマを生成する。
 * @param   owner : 送り先タスクID(通常は自タスク)。登録済みであること
 * @param   cmd : 満了時に送るコマンド(0は不可)
 * @param   period_ms : 周期 [ms]。1tick未満、またはtick数で表せない長さは不可
 * @param   reload : true 周期動作 / false 1回のみ
 * @return  タイマハンドル。失敗時はNULL
 */
erf_timer_t erf_timer_create(erf_task_id_t owner, uint8_t cmd, uint32_t period_ms, bool reload);

/**
 * @brief   タイマ開始(再開始)
 * @details 動作中に呼ぶと、その時点から計り直す。タスクから呼ぶこと(割り込みからは不可)。
 * @return  ERF_OK : 正常終了
 * @return  ERF_ERR_INVALID_ARG : timer が NULL
 * @return  ERF_ERR_INVALID_STATE : 割り込みから呼んだ
 * @return  ERF_FAIL : タイマサービスへ指示を渡せなかった(タイマは開始されていない)
 */
erf_err_t erf_timer_start(erf_timer_t timer);

/**
 * @brief   タイマ停止
 * @details 停止前に送られた満了メッセージは取り消せない(キューに残っていれば届く)。
 * @return  erf_timer_start()と同じ
 */
erf_err_t erf_timer_stop(erf_timer_t timer);

/**
 * @brief   満了メッセージが現在の動作によるものかの確認
 * @details 満了コマンドの処理関数の先頭で呼ぶ。次の場合に false を返すので、その満了は無視する。
 *          - タイマを止めた後に届いた、止める前の満了
 *          - タイマを開始し直した後に届いた、開始し直す前の満了
 *          - このタイマの満了ではないメッセージ(他タスクが同じコマンドを送ってきた場合など)
 *
 *          同じ送り先・同じコマンドを複数のタイマに割り当てた場合は、どのタイマの満了かまでは見分けられない
 *          (別のタイマの満了に true を返すことがある)。どのタイマの満了かを区別したいとき、
 *          古い満了を確実に除きたいときは、タイマごとに別のコマンドを割り当てること。
 * @param   timer : タイマハンドル
 * @param   msg : 受信した満了メッセージ
 * @return  true : 現在の動作による満了 / false : 古い満了、または満了メッセージではない
 */
bool erf_timer_is_current(erf_timer_t timer, const erf_msg_t *msg);

/**
 * @brief   直近の満了が届くまでに送れなかった回数の取得
 * @details 満了時に送り先のキューが満杯だと、満了は送れない。その回数を返す。
 *          満了コマンドの処理関数の中で呼ぶと、いま処理している満了についての値が得られる。
 *          0 なら遅れなく届いた。1以上なら、キューが詰まっていて遅れて届いた。
 *          - 1回のみのタイマ : 送り直した回数。届くまでに、およそ「回数 x 10ms」遅れている。
 *          - 周期タイマ : この満了の直前に、送れずに飛ばした周期の数。
 *            (満了がキューに複数たまっている場合は、最後に送った満了についての値になる)
 *          erf_timer_start()で0に戻る。
 * @param   timer : タイマハンドル
 * @return  送れなかった回数。timer が NULL なら0
 */
uint32_t erf_timer_get_retry_count(erf_timer_t timer);

#ifdef __cplusplus
}
#endif
#endif // __ERF_TIMER_H__

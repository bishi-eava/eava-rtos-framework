/**
 * @file    erf_task.h
 * @brief   タスク定義・起動
 * @details タスク定義の型と、タスク登録テーブルからの一括起動。
 *
 * @date    2026-10-28
 *          Copyright (c) 2026 eava,LLC.
 */
#ifndef __ERF_TASK_H__
#define __ERF_TASK_H__

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "erf_common.h"
#include "erf_msg.h"

#ifdef __cplusplus
extern "C"
{
#endif

/** @name ステータス */
// @{
/// ステータス
typedef uint8_t erf_state_t;

/// 無効(0)。この行は全て破棄とし、初期化忘れなどの不正ガードとする
#define ERF_STATE_INVALID 0
/// 初期化中。on_init()の実行中、および初期化が完了しないタスクのステータス
#define ERF_STATE_INIT    1
/// 待機。通常は初期化完了後にこのステータスとなる
#define ERF_STATE_STANDBY 2
/// タスク固有ステータスの開始値
#define ERF_STATE_USER    3
/// 遷移しない(処理関数の戻り値として使う)
#define ERF_STATE_KEEP    0xFF
// @}

/**
 * @brief   状態遷移処理関数
 * @details 状態遷移テーブルの各欄に置く。名前は処理番号ではなく動作を表すものとする。
 * @param   msg : 受信メッセージ。PTR領域は戻った後にフレームワークが解放する
 * @return  遷移先ステータス。遷移しない場合は ERF_STATE_KEEP
 */
typedef erf_state_t (*erf_state_handler_t)(erf_msg_t *msg);

/**
 * @brief   状態遷移テーブル設定
 * @details タスク定義の中で使い、[ステータス数][コマンド数] の二次元配列を登録する。
 *          例: ERF_STATE_TABLE(led_state_table),
 */
#define ERF_STATE_TABLE(table)                                  \
    .state_table = &(table)[0][0],                              \
    .state_num = sizeof(table) / sizeof((table)[0]),            \
    .cmd_num = sizeof((table)[0]) / sizeof((table)[0][0])

/**
 * @brief   タスク定義
 * @details 標準タスクは on_init と、次のどちらか一方を指定する。
 *          - 状態遷移テーブル(ERF_STATE_TABLE) : 現在のステータスとコマンドで処理関数を選ぶ。NULLの欄は破棄
 *          - on_message : ステータスを持たないタスク。全コマンドを受け取る
 *          ライブラリ連携などで独自ループが必要なタスクは entry を指定する(上記は使われない)。
 *          独自ループでも自タスクのキューはフレームワークが生成し、erf_msg_receive()で受信する。
 *          独自ループのタスクは、受信のたびに erf_msg_free() を呼ぶこと。ステータスは INIT のまま変わらない。
 *          コマンド0(ERF_CMD_NONE)は無効であり、標準タスクではフレームワークが破棄する。
 *          タスクは終了してはいけない(処理関数や独自ループから抜けて終了・自己削除しないこと)。
 *          状態遷移テーブルと on_message の両方を指定した定義、寸法の足りないテーブルは起動時にエラーとなる。
 */
typedef struct
{
    /// タスクID
    erf_task_id_t id;
    /// タスク名
    const char *name;
    /// スタックサイズ [byte]
    uint32_t stack;
    /// 優先度
    UBaseType_t priority;
    /// 実行コア(tskNO_AFFINITY可)
    BaseType_t core;
    /// 受信メッセージキュー長
    uint8_t queue_len;
    /// 初期化(タスクコンテキストで最初に1回呼ばれる)。最初のステータスを返す。NULLならSTANDBYとなる
    erf_state_t (*on_init)(void);
    /// 状態遷移テーブル([state_num][cmd_num] の先頭)。ERF_STATE_TABLE()で設定する
    const erf_state_handler_t *state_table;
    /// 状態遷移テーブルのステータス数
    uint8_t state_num;
    /// 状態遷移テーブルのコマンド数
    uint16_t cmd_num;
    /// メッセージ処理(ステータスを持たないタスク)。msg のPTR領域は戻った後にフレームワークが解放する
    void (*on_message)(erf_msg_t *msg);
    /// 独自ループ(指定時のみ)。引数にはこの定義のポインタが渡される
    void (*entry)(void *def);
} erf_task_def_t;

/**
 * @brief   タスク一括起動
 * @details 全タスクのキューを先に生成してから、各タスクを生成・起動する。
 *          そのため起動直後のタスクが、まだ起動していない他タスクへ送信しても失われない。
 *          起動モードごとに別のテーブルを渡せる。複数回呼んで追加起動してもよい。
 * @param   defs : タスク定義のポインタ配列
 * @param   num : 配列の要素数
 * @return  ERF_OK : 正常終了
 * @return  ERF_ERR_INVALID_ARG : ID範囲外、定義不足
 * @return  ERF_ERR_INVALID_STATE : ID二重登録
 * @return  ERF_ERR_NO_MEM : キューまたはタスクの生成失敗
 *
 *          エラー時の状態
 *          - ERF_ERR_INVALID_ARG / ERF_ERR_INVALID_STATE / キューの生成失敗 : 何も登録されていない。
 *          - タスクの生成失敗 : テーブルの先頭から、生成に失敗したタスクの手前までは起動済みで動き続ける。
 *            失敗したタスク以降は登録が取り消される(送信は ERF_ERR_NOT_FOUND となる)。
 *            後始末はアプリの判断とする。続けるなら、未起動の分だけのテーブルでもう一度呼べる。
 */
erf_err_t erf_task_start_all(const erf_task_def_t *const defs[], size_t num);

/**
 * @brief   自タスクID取得
 * @return  呼び出し元タスクのID。フレームワーク外のタスクからはERF_TASK_NONE
 */
erf_task_id_t erf_task_self(void);

/**
 * @brief   タスク名取得
 * @return  タスク名。未登録ならNULL
 */
const char *erf_task_get_name(erf_task_id_t id);

/**
 * @brief   現在のステータス取得
 * @details デバッグ表示や、他タスクからの参照(状態を変えない即時の参照)に使う。
 * @return  現在のステータス。未登録ならERF_STATE_INVALID
 */
erf_state_t erf_task_get_state(erf_task_id_t id);

#ifdef __cplusplus
}
#endif
#endif // __ERF_TASK_H__

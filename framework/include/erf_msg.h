/**
 * @file    erf_msg.h
 * @brief   タスク間メッセージ
 * @details 各タスク間を固定形式のメッセージで連携するための定義と関数。
 *          データ部は32bit(4byte)固定であり、4byteを超えるデータは
 *          erf_msg_alloc()で確保した領域のポインタを送る。
 *
 * @date    2026-10-28
 *          Copyright (c) 2026 eava,LLC.
 */
#ifndef __ERF_MSG_H__
#define __ERF_MSG_H__

#include "freertos/FreeRTOS.h"
#include "erf_common.h"

#ifdef __cplusplus
extern "C"
{
#endif

/**
 * @brief   コマンドなし(0)
 * @details 0は無効なコマンドとして予約し、初期化忘れなどの不正ガードとする。
 *          cmd に指定した送信はエラー、受信してもフレームワークが破棄する。
 *          reply_cmd では「応答不要」を表す。
 *          各タスクのコマンド定義は 1 から始める(先頭を xxx_CMD_NONE = ERF_CMD_NONE とする)。
 *          コマンドは8bitのため、1タスクのコマンドは 1〜255。
 */
#define ERF_CMD_NONE 0

/// メッセージデータ領域(32bit)の分割種別
typedef enum
{
    /// データなし
    ERF_MSG_TYPE_NONE = 0,
    /// 4個 x uint8
    ERF_MSG_TYPE_U8,
    /// 2個 x uint16
    ERF_MSG_TYPE_U16,
    /// 1個 x uint32
    ERF_MSG_TYPE_U32,
    /// 1個 x pointer(erf_msg_alloc()で確保した領域。所有権は受信側へ移る)
    ERF_MSG_TYPE_PTR
} erf_msg_type_t;

/// メッセージデータ領域(32bit)のunion型
typedef union
{
    /// 4個 x uint8
    uint8_t u8[4];
    /// 2個 x uint16
    uint16_t u16[2];
    /// 1個 x uint32
    uint32_t u32;
    /// 1個 x pointer
    void *p;
} erf_msg_value_t;

/**
 * @brief   タスク間メッセージ(キューに格納する型)
 * @details パディング(すき間)ができない順にメンバを並べており、大きさは12byte。
 *          パッキング指定(#pragma pack)は使わない。
 */
typedef struct
{
    /// 受信タスクが定義するコマンド(0は無効)
    uint8_t cmd;
    /// 応答に使ってほしい送信元側のコマンド(ERF_CMD_NONEなら応答不要)
    uint8_t reply_cmd;
    /// 送信元タスクID(フレームワーク外からの送信はERF_TASK_NONE)
    erf_task_id_t src;
    /// データ領域の分割種別(erf_msg_type_t)
    uint8_t type;
    /// 値型 : value内の有効バイト数(0〜4) / PTR : ポインタ先の有効バイト数
    uint32_t length;
    /// データ領域(32bit)
    erf_msg_value_t value;
} erf_msg_t;

#ifdef __cplusplus
static_assert(sizeof(erf_msg_value_t) == 4, "erf_msg_value_t must be 32bit");
static_assert(sizeof(erf_msg_t) == 12, "erf_msg_t must be 12 bytes without padding");
#else
_Static_assert(sizeof(erf_msg_value_t) == 4, "erf_msg_value_t must be 32bit");
_Static_assert(sizeof(erf_msg_t) == 12, "erf_msg_t must be 12 bytes without padding");
#endif

/** @name 送信 */
// @{
/**
 * @brief   メッセージ送信(値)
 * @details 4byte以下の値を送る。送信元(src)には自タスクIDが自動で入る。
 * @param   to : 送り先タスクID
 * @param   cmd : 送り先タスクのコマンド
 * @param   type : ERF_MSG_TYPE_NONE / U8 / U16 / U32
 * @param   value : 送信データのポインタ。関数内ですぐにコピーされるので一時領域でよい。NONEならNULL可
 * @param   length : 有効バイト数(0〜4)
 * @return  ERF_OK : 正常終了
 * @return  ERF_ERR_QUEUE_FULL : 送り先キューが満杯
 * @return  ERF_ERR_NOT_FOUND : 送り先タスクが未登録
 * @return  ERF_ERR_INVALID_ARG : 引数異常
 * @return  ERF_ERR_INVALID_STATE : 割り込みから呼んだ(割り込みからはerf_msg_send_from_isr()を使う)
 */
erf_err_t erf_msg_send(erf_task_id_t to, uint8_t cmd, erf_msg_type_t type, const void *value, size_t length);

/**
 * @brief   メッセージ送信(ポインタ)
 * @details 4byteを超えるデータを送る。
 *          成否に関わらず、呼び出し後 data の所有権は呼び出し側から離れる(失敗時は内部で解放する)。
 *          data は必ず erf_msg_alloc() で確保した領域であること(関数内の変数、static変数、malloc()の領域は不可)。
 *          例外 : 割り込みから呼んだ場合(ERF_ERR_INVALID_STATE)は、割り込みの中では解放できないため領域が残る。
 * @param   to : 送り先タスクID
 * @param   cmd : 送り先タスクのコマンド
 * @param   data : erf_msg_alloc()で確保した領域
 * @param   length : 領域の有効バイト数
 * @return  erf_msg_send()と同じ。data が NULL の時は ERF_ERR_INVALID_ARG
 */
erf_err_t erf_msg_send_ptr(erf_task_id_t to, uint8_t cmd, void *data, size_t length);

/**
 * @brief   メッセージ送信(ISRから)
 * @details 割り込みハンドラから値を送る。送信元(src)は ERF_TASK_NONE となる。失敗してもログは出さない。
 *          - ポインタ(ERF_MSG_TYPE_PTR)は送れない(ERF_ERR_INVALID_ARG)。
 *          - Flashが使えない間も動く割り込み(ESP_INTR_FLAG_IRAM 指定)からは呼べない。
 *          - 受信タスクをすぐ動かすには、*higher_priority_task_woken が pdTRUE のとき
 *            割り込みの最後で portYIELD_FROM_ISR() を呼ぶ。受信タスクが割り込みと同じコアで動く場合、
 *            呼ばないと最大1tick遅れる。
 *          - タスクから呼ぶと ERF_ERR_INVALID_STATE を返す(タスクからはerf_msg_send()を使う)。
 *            逆に、erf_msg_send()など他の送信関数を割り込みから呼んでも ERF_ERR_INVALID_STATE を返す。
 *          - 送り先のタスクは、割り込みを有効にする前に erf_task_start_all() で登録しておくこと。
 *            未登録の送り先へは ERF_ERR_NOT_FOUND を返す。
 * @param   higher_priority_task_woken : FreeRTOSのFromISR系関数と同じ。不要ならNULL
 * @return  erf_msg_send()と同じ。ERF_ERR_INVALID_STATE : タスクから呼んだ
 */
erf_err_t erf_msg_send_from_isr(erf_task_id_t to, uint8_t cmd, erf_msg_type_t type, const void *value, size_t length,
                                BaseType_t *higher_priority_task_woken);
// @}

/** @name 要求・応答(返信先付きメッセージ) */
// @{
/**
 * @brief   要求送信(値)
 * @details reply_cmd を付けて送る。受信側は erf_msg_reply() で自タスクへ reply_cmd を送り返す。
 *          複数タスクから使われる共用タスクへの要求に使う。
 *          応答はフレームワークのタスクしか受け取れない。app_main など他のタスクから応答付きで呼ぶと、
 *          送らずに ERF_ERR_INVALID_STATE を返す(reply_cmd が ERF_CMD_NONE なら送れる)。
 *          相手のステータスに合わず要求が破棄された場合、応答は返らない。
 *          必ず応答が必要なら、1回のみのタイマで時間切れも扱うこと。
 * @param   reply_cmd : 応答に使ってほしい自タスクのコマンド
 * @return  erf_msg_send()と同じ。ERF_ERR_INVALID_STATE : フレームワーク外のタスクから応答付きで呼んだ
 */
erf_err_t erf_msg_request(erf_task_id_t to, uint8_t cmd, erf_msg_type_t type, const void *value, size_t length,
                          uint8_t reply_cmd);

/**
 * @brief   要求送信(ポインタ)
 * @details erf_msg_request()のポインタ版。data の扱いは erf_msg_send_ptr() と同じ。
 */
erf_err_t erf_msg_request_ptr(erf_task_id_t to, uint8_t cmd, void *data, size_t length, uint8_t reply_cmd);

/**
 * @brief   応答送信(値)
 * @details 受け取った要求の src へ reply_cmd で送り返す。
 *          応答を後で(別の処理関数で)送る場合は、要求の src と reply_cmd を自分の変数へ控えておき、
 *          応答時に erf_msg_t へ入れ直して渡す。要求メッセージを丸ごと保存してはいけない
 *          (PTR型の領域は処理関数から戻ると解放されるため。データも必要なら erf_msg_take() で引き取る)。
 * @param   req : 受け取った要求メッセージ
 * @return  ERF_ERR_INVALID_STATE : 応答不要の要求(src または reply_cmd が未指定)
 * @return  そのほかは erf_msg_send()と同じ
 */
erf_err_t erf_msg_reply(const erf_msg_t *req, erf_msg_type_t type, const void *value, size_t length);

/**
 * @brief   応答送信(ポインタ)
 * @details erf_msg_reply()のポインタ版。data の扱いは erf_msg_send_ptr() と同じ。
 */
erf_err_t erf_msg_reply_ptr(const erf_msg_t *req, void *data, size_t length);
// @}

/** @name 受信 */
// @{
/**
 * @brief   メッセージ受信
 * @details 通常は wait に portMAX_DELAY を指定し、待っている間はタスクを休止させる。
 *          標準タスクではフレームワークが呼ぶため、独自ループ(entry)のタスクでのみ使う。
 *          独自ループでは、受信したメッセージを処理し終えるたびに必ず erf_msg_free() を呼ぶこと
 *          (呼ばないとPTR型の領域が解放されない)。
 * @param   self : 自タスクID(他タスクのIDを渡さないこと。そのタスクのメッセージを横取りしてしまう)
 * @param   msg : 受信データの格納先
 * @param   wait : 受信待ち時間
 * @return  true : 受信した / false : タイムアウトまたは未登録
 */
bool erf_msg_receive(erf_task_id_t self, erf_msg_t *msg, TickType_t wait);
// @}

/** @name 受信データの確認と取り出し */
// @{
/**
 * @brief   受信データの種別と長さの確認
 * @details 受け取ったメッセージが想定した種別・長さかを確かめる。値型(NONE / U8 / U16 / U32)は
 *          この関数で確かめてから msg->value を読む。PTR型は erf_msg_get_data() を使う。
 *          一致しなければ警告ログを出す(割り込みの中を除く)。
 *          1つのコマンドで送るデータの形(種別と長さ)は1通りに決める方針であり、データが違えば
 *          コマンドを分ける。そのため、不一致は異常として扱う。
 *          例 : if (!erf_msg_check(msg, ERF_MSG_TYPE_U32, sizeof(uint32_t))) { return; }
 * @param   msg : 受信したメッセージ
 * @param   type : 想定する種別
 * @param   length : 想定する有効バイト数(値型は0〜4、PTR型はポインタ先のバイト数)
 * @return  true : 一致 / false : 不一致、または msg がNULL
 */
bool erf_msg_check(const erf_msg_t *msg, erf_msg_type_t type, size_t length);

/**
 * @brief   ポインタの取り出し(大きさ指定)
 * @details PTR型で、ポインタ先の長さが size と一致する時だけポインタを返す。
 *          一致しなければ警告ログを出してNULLを返す。通常は型名で書ける erf_msg_get_data() を使う。
 *          所有権は移らない(領域は処理関数から戻った後にフレームワークが解放する)。
 *          引き取りたい時は、確認の後で erf_msg_take() を呼ぶ。
 * @param   msg : 受信したメッセージ
 * @param   size : 想定するポインタ先のバイト数
 * @return  ポインタ。不一致ならNULL
 */
void *erf_msg_get_ptr(const erf_msg_t *msg, size_t size);

/**
 * @brief   ポインタの取り出し(型名指定)
 * @details マクロ。第2引数には型名を書く。PTR型で、長さがその型の大きさと一致する時だけ、
 *          その型のポインタを返す。確認する大きさと読み出す型が必ず一致する。
 *          例 : log_text_t *data = erf_msg_get_data(msg, log_text_t);
 *               if (data == NULL) { return; }
 *          見分けているのは大きさだけなので、同じ大きさの別の型は区別できない。
 * @param   msg : 受信したメッセージ
 * @param   type : 型名
 * @return  type型のポインタ。不一致ならNULL
 */
#define erf_msg_get_data(msg, type) ((type *)erf_msg_get_ptr((msg), sizeof(type)))
// @}

/** @name ポインタ領域 */
// @{
/**
 * @brief   ポインタ送信用の領域確保
 * @details 0で初期化した領域を確保する。未解放数をカウントする。
 * @return  確保した領域。失敗時はNULL
 */
void *erf_msg_alloc(size_t size);

/**
 * @brief   ポインタ送信用の領域確保(型名指定)
 * @details マクロ。引数には型名を書く。その型の大きさで erf_msg_alloc() を呼び、その型のポインタを返す。
 *          例 : log_text_t *data = erf_msg_alloc_data(log_text_t);
 * @param   type : 型名
 * @return  type型のポインタ。失敗時はNULL
 */
#define erf_msg_alloc_data(type) ((type *)erf_msg_alloc(sizeof(type)))

/**
 * @brief   メッセージのポインタ領域解放
 * @details PTR型なら領域を解放してメッセージを空にする。それ以外は何もしない。
 *          標準タスクではフレームワークが処理関数の後に呼ぶ(処理関数の中で呼ぶ必要はない)。
 *          独自ループ(entry)のタスクは、受信のたびに自分で呼ぶ。
 */
void erf_msg_free(erf_msg_t *msg);

/**
 * @brief   所有権の引き取り
 * @details メッセージのポインタを返し、メッセージ側は空にする(フレームワークは解放しなくなる)。
 *          受け取ったデータをそのまま別タスクへ転送する場合などに使う。
 *          以後の解放(erf_msg_data_free)または転送は呼び出し側の責任。
 * @return  ポインタ。PTR型でなければNULL
 */
void *erf_msg_take(erf_msg_t *msg);

/**
 * @brief   引き取った領域の解放
 * @details erf_msg_alloc() / erf_msg_take() で得た、自分が所有している領域を解放する。free()を直接呼ばないこと。
 *          受信メッセージの msg->value.p をこの関数へ渡してはいけない(フレームワークも解放するため二重解放になる)。
 *          受信した領域を自分で解放したいときは、erf_msg_take() で引き取ってから渡す。
 */
void erf_msg_data_free(void *data);

/**
 * @brief   未解放領域数の取得
 * @details erf_msg_alloc()で確保し、まだ解放されていない領域の数。増え続けるならリーク。
 */
int32_t erf_msg_get_alloc_count(void);
// @}

#ifdef __cplusplus
}
#endif
#endif // __ERF_MSG_H__

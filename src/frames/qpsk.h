#pragma once
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <math.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

/* ===================== ПАРАМЕТРЫ ===================== */
static const double SAMPLE_RATE     = 1e6;

static const double SUB_FREQ        = 1.0e5;    /* поднесущая 100 кГц */
static const int    SPS             = 8;        /* samples per symbol */

/* Нормированная амплитуда для CF32. */
static const double AMPLITUDE       = 0.75;

/* Ограничение размера буфера в комплексных отсчётах. */
static const size_t FIXED_MTU       = 1920;

/* Четыре пустых символа перед преамбулой. */
static const int    BIT_SHIFT       = 4;

/* п.1: фиксированный payload (4 байта = 32 бита = 16 QPSK-символов) */
static const uint8_t FIXED_PAYLOAD[4] = { 0xAA, 0x55, 0xFF, 0x00 };

static const int    PREAMBLE_SYMS   = 64;
static const int    SYNC_LEN        = 13;

/* п.7: режим пауз */
typedef enum {
    MUTE_OFF = 0,
    MUTE_FRAME,
    MUTE_SYMBOL
} mute_mode_t;

static mute_mode_t MUTE_MODE = MUTE_FRAME;

/* ===================== Barker-13 ===================== */
static const int barker13[13] = {+1,+1,+1,+1,+1,-1,-1,+1,+1,-1,+1,-1,+1};

/* ===================== QPSK-маппинг (Грей) =====================
 * 00 → (+s,+s)
 * 01 → (-s,+s)
 * 11 → (-s,-s)
 * 10 → (+s,-s)
 * s = 1/√2 → средняя мощность 1
 */
static void qpsk_map(int b0, int b1, double *i, double *q)
{
    double s = 1.0 / sqrt(2.0);
    if (b0 == 0 && b1 == 0) { *i = +s; *q = +s; }
    else if (b0 == 0 && b1 == 1) { *i = -s; *q = +s; }
    else if (b0 == 1 && b1 == 1) { *i = -s; *q = -s; }
    else                         { *i = +s; *q = -s; }
}

/* ===================== ГЕНЕРАЦИЯ КАДРА ===================== */
static size_t build_frame(float *out, size_t max_samples, int mute_frame)
{
    const int nbits = (int)(sizeof(FIXED_PAYLOAD) * 8);
    const int nsym_payload = nbits / 2;

    size_t nsym = (size_t)BIT_SHIFT
                + (size_t)PREAMBLE_SYMS
                + (size_t)SYNC_LEN
                + (size_t)nsym_payload;
    size_t nsamp = nsym * (size_t)SPS;
    if (nsamp > max_samples) return 0;

    /* Вариант A: нечётный кадр = чистая тишина */
    if (mute_frame) {
        memset(out, 0, 2 * nsamp * sizeof(float));
        return nsamp;
    }

    size_t k = 0;

    #define EMIT_SYM(I_, Q_)                                                \
        do {                                                                \
            for (int _j = 0; _j < SPS; _j++, k++) {                         \
                double _t  = (double)k / SAMPLE_RATE;                       \
                double _ph = 2.0 * M_PI * SUB_FREQ * _t;                    \
                out[2*k + 0] = (float)(AMPLITUDE * ((I_) * cos(_ph)         \
                                                  - (Q_) * sin(_ph)));      \
                out[2*k + 1] = (float)(AMPLITUDE * ((I_) * sin(_ph)         \
                                                  + (Q_) * cos(_ph)));      \
            }                                                               \
        } while (0)

    /* п.5: 4 пустых символа в начале */
    for (int s = 0; s < BIT_SHIFT; s++) EMIT_SYM(0.0, 0.0);

    /* Преамбула: +1 по I — BPSK-пилот для АРУ */
    for (int s = 0; s < PREAMBLE_SYMS; s++) EMIT_SYM(+1.0, 0.0);

    /* Barker-13 по I */
    for (int s = 0; s < SYNC_LEN; s++)
        EMIT_SYM((double)barker13[s], 0.0);

    /* Payload: QPSK, при MUTE_SYMBOL — каждый 2-й символ в ноль */
    for (int s = 0; s < nsym_payload; s++) {
        int b = s * 2;
        int byte_idx = b / 8;
        int bit_idx  = b % 8;
        int b0 = (FIXED_PAYLOAD[byte_idx] >> (7 - bit_idx))     & 1;
        int b1 = (FIXED_PAYLOAD[byte_idx] >> (7 - bit_idx - 1)) & 1;

        if (MUTE_MODE == MUTE_SYMBOL && (s % 2) == 1) {
            EMIT_SYM(0.0, 0.0);
        } else {
            double i, q;
            qpsk_map(b0, b1, &i, &q);
            EMIT_SYM(i, q);
        }
    }
    #undef EMIT_SYM

    return nsamp;
}

/* ===================== ПОИСК SYNC ===================== */
static long find_frame(const float *buf, size_t n, double thresh)
{
    size_t sync_samps = (size_t)SYNC_LEN * (size_t)SPS;
    if (n < sync_samps) return -1;

    long best_pos = -1;
    double peak = thresh;
    for (size_t pos = 0; pos + sync_samps <= n; pos++) {
        double re = 0.0, im = 0.0;
        for (int s = 0; s < SYNC_LEN; s++) {
            int sym = barker13[s];
            for (int j = 0; j < SPS; j++) {
                size_t idx = pos + (size_t)s * SPS + (size_t)j;
                double t   = (double)(s * SPS + j) / SAMPLE_RATE;
                double c   = cos(2.0 * M_PI * SUB_FREQ * t);
                double sn  = sin(2.0 * M_PI * SUB_FREQ * t);
                double xi  = buf[2*idx + 0];
                double xq  = buf[2*idx + 1];
                re += (xi*c + xq*sn) * sym;
                im += (xq*c - xi*sn) * sym;
            }
        }
        double mag = sqrt(re*re + im*im) / (double)sync_samps;
        if (mag > peak) { peak = mag; best_pos = (long)pos; }
    }
    return best_pos;
}

/* ===================== ДЕМОДУЛЯЦИЯ QPSK + СОЗВЕЗДИЕ ===================== */
static int decode_payload_qpsk(const float *buf, size_t n, size_t sync_pos,
                               const uint8_t *expected, size_t exp_len,
                               FILE *cons_out)
{
    size_t data_start = sync_pos + (size_t)SYNC_LEN * (size_t)SPS;

    size_t nbits = exp_len * 8;
    size_t nsym  = nbits / 2;
    if (data_start + nsym * (size_t)SPS > n) return -1;

    /* Индекс фазы относительно начала сформированного кадра. */
    const size_t lead = (size_t)(BIT_SHIFT + PREAMBLE_SYMS) * SPS;
    #define READ_SYM(IDX, OUT_I, OUT_Q) ({                                 \
        size_t _s  = data_start + (IDX) * (size_t)SPS;                     \
        double _re = 0.0, _im = 0.0;                                       \
        for (int _j = 0; _j < SPS; _j++) {                                 \
            double _t  = (double)(_s + _j - sync_pos + lead) / SAMPLE_RATE;                         \
            double _c  = cos(2.0 * M_PI * SUB_FREQ * _t);                  \
            double _sn = sin(2.0 * M_PI * SUB_FREQ * _t);                  \
            double _xi = buf[2*(_s + _j) + 0];                             \
            double _xq = buf[2*(_s + _j) + 1];                             \
            _re += _xi * _c + _xq * _sn;                                   \
            _im += _xq * _c - _xi * _sn;                                   \
        }                                                                  \
        (OUT_I) = _re;                                                     \
        (OUT_Q) = _im;                                                     \
    })

    uint8_t bytes[32];
    memset(bytes, 0, sizeof(bytes));

    for (size_t s = 0; s < nsym; s++) {
        double i, q;
        READ_SYM(s, i, q);

        /* п.2: пишем символ в файл созвездия */
        if (cons_out) {
            float pair[2] = { (float)i, (float)q };
            fwrite(pair, sizeof(float), 2, cons_out);
        }

        /* QPSK-демод: знак I и Q */
        int b0 = (i < 0.0) ? 1 : 0;
        int b1 = (q < 0.0) ? 1 : 0;

        /* обратный Грей */
        int bit0, bit1;
        if      (b0 == 0 && b1 == 0) { bit0 = 0; bit1 = 0; } /* 00 */
        else if (b0 == 1 && b1 == 0) { bit0 = 0; bit1 = 1; } /* 01 */
        else if (b0 == 1 && b1 == 1) { bit0 = 1; bit1 = 1; } /* 11 */
        else                         { bit0 = 1; bit1 = 0; } /* 10 */

        size_t b = s * 2;
        bytes[b / 8] |= (uint8_t)(bit0 << (7 - b % 8));
        bytes[(b+1) / 8] |= (uint8_t)(bit1 << (7 - (b+1) % 8));
    }
    #undef READ_SYM

    for (size_t i = 0; i < exp_len; i++) {
        if (bytes[i] != expected[i]) return -1;
    }
    return 0;
}

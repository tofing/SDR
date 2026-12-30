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

static const int    PREAMBLE_SYMS   = 64;
static const int    SYNC_LEN        = 13;
static const int    MAX_PAYLOAD     = 256;

/* ===================== Barker-13 ===================== */
static const int barker13[13] = {+1,+1,+1,+1,+1,-1,-1,+1,+1,-1,+1,-1,+1};

/* ===================== CRC32 ===================== */
static uint32_t crc32_(const uint8_t *p, size_t n)
{
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; i++) {
        c ^= p[i];
        for (int k = 0; k < 8; k++)
            c = (c >> 1) ^ (0xEDB88320u & (-(int32_t)(c & 1)));
    }
    return ~c;
}

/* ===================== ГЕНЕРАЦИЯ КАДРА =====================
 * BPSK на поднесущей SUB_FREQ.
 * out — массив 2*max_samples float (I,Q,I,Q,...).
 * Возвращает число комплексных сэмплов (0 — если не влезло).
 */
static size_t build_frame(const char *text,
                          float *out,
                          size_t max_samples)
{
    size_t plen = strlen(text);
    if (plen > (size_t)MAX_PAYLOAD) return 0;

    /* payload = len(4 LE) || text || crc32(text,plen)(4 LE) */
    uint8_t payload[MAX_PAYLOAD + 8];
    memcpy(payload + 4, text, plen);

    uint32_t len32 = (uint32_t)plen;
    payload[0] = (len32 >>  0) & 0xFF;
    payload[1] = (len32 >>  8) & 0xFF;
    payload[2] = (len32 >> 16) & 0xFF;
    payload[3] = (len32 >> 24) & 0xFF;

    uint32_t crc = crc32_((const uint8_t *)text, plen);
    payload[plen + 4] = (crc >>  0) & 0xFF;
    payload[plen + 5] = (crc >>  8) & 0xFF;
    payload[plen + 6] = (crc >> 16) & 0xFF;
    payload[plen + 7] = (crc >> 24) & 0xFF;

    size_t nbytes = plen + 8;
    size_t nbits  = nbytes * 8;
    size_t nsym   = (size_t)PREAMBLE_SYMS + (size_t)SYNC_LEN + nbits;
    size_t nsamp  = nsym * (size_t)SPS;
    if (nsamp > max_samples) return 0;

    size_t k = 0;

    #define EMIT_SYM(SYM)                                                  \
        do {                                                               \
            for (int _j = 0; _j < SPS; _j++, k++) {                        \
                double _t  = (double)k / SAMPLE_RATE;                      \
                double _ph = 2.0 * M_PI * SUB_FREQ * _t;                   \
                out[2*k + 0] = (float)((SYM) * cos(_ph));                  \
                out[2*k + 1] = (float)((SYM) * sin(_ph));                  \
            }                                                              \
        } while (0)

    for (int s = 0; s < PREAMBLE_SYMS; s++) EMIT_SYM(+1);
    for (int s = 0; s < SYNC_LEN;      s++) EMIT_SYM(barker13[s]);
    for (size_t b = 0; b < nbits; b++) {
        int bit = (payload[b / 8] >> (b % 8)) & 1;
        EMIT_SYM(bit ? +1 : -1);
    }
    #undef EMIT_SYM

    return nsamp;
}

/* ===================== ПОИСК SYNC =====================
 * Возвращает позицию первого сэмпла sync (0..n-sync_samps) или -1.
 */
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
                /* x * conj(carrier) */
                re += (xi*c + xq*sn) * sym;
                im += (xq*c - xi*sn) * sym;
            }
        }
        double mag = sqrt(re*re + im*im) / (double)sync_samps;
        if (mag > peak) { peak = mag; best_pos = (long)pos; }
    }
    return best_pos;
}

/* ===================== ДЕМОДУЛЯЦИЯ =====================
 * sync_pos — позиция первого сэмпла sync.
 * Возвращает 0 при успехе, -1 при ошибке.
 */
static int decode_payload(const float *buf, size_t n, size_t sync_pos,
                          char *out, size_t outlen)
{
    size_t data_start = sync_pos + (size_t)SYNC_LEN * (size_t)SPS;

    /* Индекс фазы относительно начала сформированного кадра. */
    const size_t lead = (size_t)PREAMBLE_SYMS * SPS;
    #define READ_BIT(IDX) ({                                               \
        size_t _s  = data_start + (IDX) * (size_t)SPS;                     \
        double _re = 0.0;                                                  \
        for (int _j = 0; _j < SPS; _j++) {                                 \
            double _t  = (double)(_s + _j - sync_pos + lead) / SAMPLE_RATE;                         \
            double _c  = cos(2.0 * M_PI * SUB_FREQ * _t);                  \
            double _sn = sin(2.0 * M_PI * SUB_FREQ * _t);                  \
            double _xi = buf[2*(_s + _j) + 0];                             \
            double _xq = buf[2*(_s + _j) + 1];                             \
            _re += _xi * _c + _xq * _sn;                                   \
        }                                                                  \
        (_re > 0.0) ? 1 : 0;                                               \
    })

    /* 32 бита длины */
    if (data_start + (size_t)32 * SPS > n) return -1;
    uint32_t plen = 0;
    for (int b = 0; b < 32; b++)
        plen |= (uint32_t)READ_BIT(b) << b;
    if (plen > (uint32_t)MAX_PAYLOAD) return -1;

    size_t total_bytes = (size_t)plen + 4;         /* payload + crc */
    size_t total_bits  = total_bytes * 8;
    if (data_start + (size_t)32 * SPS + total_bits * (size_t)SPS > n)
        return -1;

    uint8_t bytes[MAX_PAYLOAD + 4];
    memset(bytes, 0, sizeof(bytes));
    for (size_t b = 0; b < total_bits; b++) {
        int bit = READ_BIT((size_t)32 + b);
        if (bit) bytes[b / 8] |= (uint8_t)(1u << (b % 8));
    }
    #undef READ_BIT

    uint32_t rxcrc =  (uint32_t)bytes[plen + 0]
                   | ((uint32_t)bytes[plen + 1] << 8)
                   | ((uint32_t)bytes[plen + 2] << 16)
                   | ((uint32_t)bytes[plen + 3] << 24);
    uint32_t calc = crc32_(bytes, plen);
    if (rxcrc != calc) return -1;

    size_t cl = (size_t)plen < outlen - 1 ? (size_t)plen : outlen - 1;
    memcpy(out, bytes, cl);
    out[cl] = '\0';
    return 0;
}

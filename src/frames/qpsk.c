/* ============================================================
 *  qpsk.c — PlutoSDR one-way link
 *
 *  QPSK + фиксированный payload + созвездие + паузы.
 *
 *  Режимы:
 *    ./qpsk --tx                — циклически шлёт QPSK-кадр,
 *                                     каждый 2-й кадр отключается
 *    ./qpsk --rx                — демодулирует, пишет constellation.cf32
 *    ./qpsk --rx-raw 5          — пишет 5 секунд сырого IQ в
 *                                     rx_capture.cf32
 *
 *  Режимы пауз:
 *    --mute-frame   (по умолчанию) чётный кадр — сигнал,
 *                                  нечётный — тишина
 *    --mute-symbol                внутри payload каждый 2-й
 *                                  QPSK-символ = 0
 *    --mute-off                   все кадры без пропусков
 *
 *  Формат CF32: 1 сэмпл = 2 float (I, Q).
 * ============================================================ */
#define _GNU_SOURCE
#include <SoapySDR/Device.h>
#include <SoapySDR/Formats.h>
#include <SoapySDR/Errors.h>
#include <signal.h>
#include <unistd.h>
#include "qpsk.h"

static const char  *SDR_URI         = "usb:";
static const double CENTER_FREQ     = 800e6;
static const double GAIN_RX         = 40.0;
static const double GAIN_TX         = -20.0;
static const long   TIMEOUT_US      = 500000;
static volatile sig_atomic_t stop_flag = 0;
static void on_sigint(int s) { (void)s; stop_flag = 1; }

static void usage(const char *p) {
    fprintf(stderr,
        "usage:\n"
        "  %s --tx [--mute-frame|--mute-symbol|--mute-off]\n"
        "  %s --rx\n"
        "  %s --rx-raw SECONDS\n",
        p, p, p);
}

int main(int argc, char **argv)
{
    signal(SIGINT, on_sigint);
    if (argc < 2) { usage(argv[0]); return 1; }

    int is_tx = 0, is_rx = 0, is_raw = 0;
    double capture_sec = 5.0;

    for (int i = 1; i < argc; i++) {
        if      (!strcmp(argv[i], "--tx"))        is_tx = 1;
        else if (!strcmp(argv[i], "--rx-raw")) {
            is_rx = 1; is_raw = 1;
            if (i + 1 < argc) capture_sec = atof(argv[++i]);
        }
        else if (!strcmp(argv[i], "--rx"))        is_rx = 1;
        else if (!strcmp(argv[i], "--mute-frame"))  MUTE_MODE = MUTE_FRAME;
        else if (!strcmp(argv[i], "--mute-symbol")) MUTE_MODE = MUTE_SYMBOL;
        else if (!strcmp(argv[i], "--mute-off"))    MUTE_MODE = MUTE_OFF;
        else { usage(argv[0]); return 1; }
    }
    if (is_tx == is_rx) { usage(argv[0]); return 1; }

    /* --- Открываем устройство --- */
    SoapySDRKwargs args = {0};
    SoapySDRKwargs_set(&args, "driver", "plutosdr");
    SoapySDRKwargs_set(&args, "uri", SDR_URI);

    SoapySDRDevice *sdr = SoapySDRDevice_make(&args);
    SoapySDRKwargs_clear(&args);
    if (!sdr) {
        fprintf(stderr, "make: %s\n", SoapySDRDevice_lastError());
        return 1;
    }

    size_t channels[] = {0};
    const int dir = is_tx ? SOAPY_SDR_TX : SOAPY_SDR_RX;

    SoapySDRDevice_setSampleRate(sdr, dir, 0, SAMPLE_RATE);
    SoapySDRDevice_setFrequency (sdr, dir, 0, CENTER_FREQ, NULL);
    SoapySDRDevice_setBandwidth (sdr, dir, 0, SAMPLE_RATE);
    SoapySDRDevice_setGain      (sdr, dir, 0, is_tx ? GAIN_TX : GAIN_RX);

    SoapySDRStream *stream = SoapySDRDevice_setupStream(
        sdr, dir, SOAPY_SDR_CF32, channels, 1, NULL);
    if (!stream) {
        fprintf(stderr, "setupStream: %s\n", SoapySDRDevice_lastError());
        SoapySDRDevice_unmake(sdr);
        return 1;
    }

    /* п.6: MTU = 1920, но не больше, чем даёт железо */
    size_t mtu = FIXED_MTU;
    size_t hw_mtu = SoapySDRDevice_getStreamMTU(sdr, stream);
    if (hw_mtu > 0 && hw_mtu < mtu) {
        fprintf(stderr, "[warn] hw MTU=%zu < requested %zu\n", hw_mtu, mtu);
        mtu = hw_mtu;
    }
    fprintf(stderr, "[init] %s MTU=%zu\n", is_tx ? "TX" : "RX", mtu);

    /* ===================== TX ===================== */
    if (is_tx) {
        float *frame = malloc(2 * mtu * sizeof(float));
        if (!frame) return 1;

        size_t fs_full = build_frame(frame, mtu, 0);
        if (!fs_full) {
            fprintf(stderr, "Frame exceeds MTU=%zu\n", mtu);
            free(frame); return 1;
        }

        float *frame_mute = malloc(2 * mtu * sizeof(float));
        if (!frame_mute) { free(frame); return 1; }
        size_t fs_mute = build_frame(frame_mute, mtu, 1);
        if (!fs_mute) { free(frame); free(frame_mute); return 1; }

        fprintf(stderr, "[TX] QPSK frame %zu samples (full), %zu (mute), amp=%.2f, mute_mode=%d\n",
                fs_full, fs_mute, AMPLITUDE, (int)MUTE_MODE);

        SoapySDRDevice_activateStream(sdr, stream, 0, 0, 0);
        long long hw = SoapySDRDevice_getHardwareTime(sdr, NULL) + 100000000LL;
        const long long period = 200000000LL; /* 200 мс */

        unsigned long tx_idx = 0;
        while (!stop_flag) {
            int mute = (MUTE_MODE == MUTE_FRAME) && (tx_idx & 1);
            const void *buffs[] = { mute ? frame_mute : frame };
            size_t fs = mute ? fs_mute : fs_full;

            int flags = SOAPY_SDR_HAS_TIME;
            int st = SoapySDRDevice_writeStream(sdr, stream, buffs, fs,
                                                &flags, hw, TIMEOUT_US);
            if (st < 0)
                fprintf(stderr, "[TX-ERR] %d %s\n", st, SoapySDRDevice_lastError());
            else
                fprintf(stderr, "[TX] %s %d @ %lld\n",
                        mute ? "MUTE" : "DATA", st, hw);

            hw += period;
            tx_idx++;
        }
        free(frame);
        free(frame_mute);
    }
    /* ===================== RX-RAW ===================== */
    else if (is_raw) {
        SoapySDRDevice_activateStream(sdr, stream, 0, 0, 0);
        float *buf = malloc(2 * mtu * sizeof(float));
        if (!buf) { fprintf(stderr, "malloc fail\n"); return 1; }

        const char *outname = "rx_capture.cf32";
        FILE *fp = fopen(outname, "wb");
        if (!fp) { fprintf(stderr, "cannot open %s\n", outname); free(buf); return 1; }

        uint64_t total_samples = (uint64_t)(capture_sec * SAMPLE_RATE);
        uint64_t written = 0;

        fprintf(stderr, "[RX-RAW] writing %.1f s (%llu samples) to %s\n",
                capture_sec, (unsigned long long)total_samples, outname);

        while (!stop_flag && written < total_samples) {
            void *buffs[] = { buf };
            int flags = 0; long long t = 0;
            int sr = SoapySDRDevice_readStream(sdr, stream, buffs, mtu,
                                               &flags, &t, TIMEOUT_US);
            if (sr < 0) {
                if (sr != SOAPY_SDR_TIMEOUT)
                    fprintf(stderr, "[RX-ERR] %d %s\n", sr, SoapySDRDevice_lastError());
                continue;
            }
            fwrite(buf, 2 * sizeof(float), (size_t)sr, fp);
            written += (uint64_t)sr;
        }
        fclose(fp); free(buf);
        fprintf(stderr, "[RX-RAW] done. %llu samples written.\n",
                (unsigned long long)written);
    }
    /* ===================== RX (QPSK + constellation) ===================== */
    else {
        SoapySDRDevice_activateStream(sdr, stream, 0, 0, 0);
        float *buf = malloc(2 * mtu * sizeof(float));
        if (!buf) { fprintf(stderr, "malloc fail\n"); return 1; }

        FILE *cons_fp = fopen("constellation.cf32", "wb");
        if (!cons_fp) fprintf(stderr, "warn: cannot open constellation.cf32\n");

        size_t iter = 0;
        while (!stop_flag) {
            void *buffs[] = { buf };
            int flags = 0; long long t = 0;
            int sr = SoapySDRDevice_readStream(sdr, stream, buffs, mtu,
                                               &flags, &t, TIMEOUT_US);
            if (sr < 0) {
                if (sr != SOAPY_SDR_TIMEOUT)
                    fprintf(stderr, "[RX-ERR] %d %s\n", sr, SoapySDRDevice_lastError());
                continue;
            }

            /* порог масштабируем под AMPLITUDE */
            long pos = find_frame(buf, (size_t)sr, 0.3 * AMPLITUDE);
            if (pos >= 0) {
                if (decode_payload_qpsk(buf, (size_t)sr, (size_t)pos,
                                        FIXED_PAYLOAD,
                                        sizeof(FIXED_PAYLOAD),
                                        cons_fp) == 0) {
                    printf("\n*** RX: QPSK OK (iter %zu, pos %ld) ***\n",
                           iter, pos);
                    fflush(stdout);
                } else {
                    printf("[RX] sync @ %ld but payload mismatch (iter %zu)\n",
                           pos, iter);
                }
            }
            iter++;
        }
        if (cons_fp) fclose(cons_fp);
        free(buf);
        fprintf(stderr, "[RX] constellation saved to constellation.cf32\n");
    }

    SoapySDRDevice_deactivateStream(sdr, stream, 0, 0);
    SoapySDRDevice_closeStream(sdr, stream);
    SoapySDRDevice_unmake(sdr);
    return 0;
}

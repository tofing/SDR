/* ============================================================
 *  bpsk.c — PlutoSDR one-way link
 *
 *  Режимы:
 *    ./bpsk --tx "HELLO"       — циклически шлёт BPSK-кадр
 *    ./bpsk --rx               — демодулирует и печатает текст
 *    ./bpsk --rx-raw 5         — пишет 5 секунд сырого IQ в
 *                                    rx_capture.cf32
 *
 *  Формат CF32: 1 сэмпл = 2 float (I, Q).
 * ============================================================ */
#define _GNU_SOURCE
#include <SoapySDR/Device.h>
#include <SoapySDR/Formats.h>
#include <SoapySDR/Errors.h>
#include <signal.h>
#include <unistd.h>
#include "bpsk.h"

static const char  *SDR_URI         = "usb:";
static const double CENTER_FREQ     = 800e6;
static const double GAIN_RX         = 40.0;
static const double GAIN_TX         = -20.0;
static const long   TIMEOUT_US      = 500000;
static const int    FRAME_REPEAT_MS = 200;
static const size_t RX_MTU_LIMIT    = 65536;
static volatile sig_atomic_t stop_flag = 0;
static void on_sigint(int s) { (void)s; stop_flag = 1; }

static void usage(const char *p) {
    fprintf(stderr,
        "usage:\n"
        "  %s --tx \"TEXT\"       send BPSK frame repeatedly\n"
        "  %s --rx                receive + demodulate\n"
        "  %s --rx-raw SECONDS    capture raw IQ to rx_capture.cf32\n",
        p, p, p);
}

int main(int argc, char **argv)
{
    signal(SIGINT, on_sigint);

    if (argc < 2) { usage(argv[0]); return 1; }

    int is_tx = 0, is_rx = 0, is_raw = 0;
    const char *text = NULL;
    double capture_sec = 5.0;

    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--tx")) {
            is_tx = 1;
            if (i + 1 < argc) text = argv[++i];
        } else if (!strcmp(argv[i], "--rx-raw")) {
            is_rx = 1;
            is_raw = 1;
            if (i + 1 < argc) capture_sec = atof(argv[++i]);
        } else if (!strcmp(argv[i], "--rx")) {
            is_rx = 1;
        } else {
            usage(argv[0]); return 1;
        }
    }
    if ((is_tx && is_rx) || (!is_tx && !is_rx) || (is_tx && !text)) {
        usage(argv[0]); return 1;
    }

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
    SoapySDRDevice_setGain      (sdr, dir, 0, is_tx ? GAIN_TX : GAIN_RX);

    SoapySDRStream *stream = SoapySDRDevice_setupStream(
        sdr, dir, SOAPY_SDR_CF32, channels, 1, NULL);
    if (!stream) {
        fprintf(stderr, "setupStream: %s\n", SoapySDRDevice_lastError());
        SoapySDRDevice_unmake(sdr);
        return 1;
    }

    size_t mtu = SoapySDRDevice_getStreamMTU(sdr, stream);
    if (mtu > RX_MTU_LIMIT) mtu = RX_MTU_LIMIT;
    fprintf(stderr, "[init] %s MTU=%zu\n", is_tx ? "TX" : "RX", mtu);

    /* ===================== TX ===================== */
    if (is_tx) {
        float *frame = malloc(2 * mtu * sizeof(float));
        if (!frame) { fprintf(stderr, "malloc fail\n"); return 1; }

        size_t fs = build_frame(text, frame, mtu);
        if (!fs) {
            fprintf(stderr, "Message too long or frame exceeds MTU=%zu\n", mtu);
            free(frame);
            return 1;
        }
        fprintf(stderr, "[TX] frame %zu samples, text=\"%s\"\n", fs, text);

        SoapySDRDevice_activateStream(sdr, stream, 0, 0, 0);

        long long hw = SoapySDRDevice_getHardwareTime(sdr, NULL) + 100000000LL;
        const long long period = (long long)FRAME_REPEAT_MS * 1000000LL;

        while (!stop_flag) {
            const void *buffs[] = { frame };
            int flags = SOAPY_SDR_HAS_TIME;
            int st = SoapySDRDevice_writeStream(sdr, stream, buffs, fs,
                                                &flags, hw, TIMEOUT_US);
            if (st < 0) {
                fprintf(stderr, "[TX-ERR] %d %s\n", st,
                        SoapySDRDevice_lastError());
            } else {
                fprintf(stderr, "[TX] sent %d @ %lld\n", st, hw);
            }
            hw += period;
        }
        free(frame);
    }
    /* ===================== RX-RAW ===================== */
    else if (is_raw) {
        SoapySDRDevice_activateStream(sdr, stream, 0, 0, 0);

        float *buf = malloc(2 * mtu * sizeof(float));
        if (!buf) { fprintf(stderr, "malloc fail\n"); return 1; }

        const char *outname = "rx_capture.cf32";
        FILE *fp = fopen(outname, "wb");
        if (!fp) {
            fprintf(stderr, "cannot open %s\n", outname);
            free(buf);
            return 1;
        }

        size_t total_samples = (size_t)(capture_sec * SAMPLE_RATE);
        size_t written = 0;

        fprintf(stderr, "[RX-RAW] writing %.1f s (%zu samples) to %s\n",
                capture_sec, total_samples, outname);

        while (!stop_flag && written < total_samples) {
            void *buffs[] = { buf };
            int flags = 0;
            long long t = 0;
            int sr = SoapySDRDevice_readStream(sdr, stream, buffs, mtu,
                                               &flags, &t, TIMEOUT_US);
            if (sr < 0) {
                if (sr != SOAPY_SDR_TIMEOUT)
                    fprintf(stderr, "[RX-ERR] %d %s\n", sr,
                            SoapySDRDevice_lastError());
                continue;
            }
            /* CF32: 1 сэмпл = 2 float (I,Q) */
            fwrite(buf, 2 * sizeof(float), (size_t)sr, fp);
            written += (size_t)sr;
        }
        fclose(fp);
        free(buf);

        fprintf(stderr, "[RX-RAW] done. %zu samples written.\n", written);
    }
    /* ===================== RX (demod) ===================== */
    else {
        SoapySDRDevice_activateStream(sdr, stream, 0, 0, 0);

        float *buf = malloc(2 * mtu * sizeof(float));
        if (!buf) { fprintf(stderr, "malloc fail\n"); return 1; }

        FILE *fp = fopen("rx_capture.cf32", "wb");
        if (!fp) fprintf(stderr, "warn: cannot open rx_capture.cf32\n");

        size_t iter = 0;
        while (!stop_flag) {
            void *buffs[] = { buf };
            int flags = 0;
            long long t = 0;
            int sr = SoapySDRDevice_readStream(sdr, stream, buffs, mtu,
                                               &flags, &t, TIMEOUT_US);
            if (sr < 0) {
                if (sr != SOAPY_SDR_TIMEOUT)
                    fprintf(stderr, "[RX-ERR] %d %s\n", sr,
                            SoapySDRDevice_lastError());
                continue;
            }
            if (fp) {
                fwrite(buf, 2 * sizeof(float), (size_t)sr, fp);
                fflush(fp);
            }

            long pos = find_frame(buf, (size_t)sr, 0.3);
            if (pos >= 0) {
                char out[512];
                if (decode_payload(buf, (size_t)sr, (size_t)pos,
                                   out, sizeof(out)) == 0) {
                    printf("\n*** RX: \"%s\" (iter %zu, pos %ld) ***\n",
                           out, iter, pos);
                    fflush(stdout);
                } else {
                    printf("[RX] sync @ %ld but CRC fail (iter %zu)\n",
                           pos, iter);
                }
            }
            iter++;
        }
        if (fp) fclose(fp);
        free(buf);
    }

    SoapySDRDevice_deactivateStream(sdr, stream, 0, 0);
    SoapySDRDevice_closeStream(sdr, stream);
    SoapySDRDevice_unmake(sdr);
    return 0;
}

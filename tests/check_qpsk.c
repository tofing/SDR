#include "../src/frames/qpsk.h"

int main(void)
{
    float buffer[2 * 1920] = {0};
    const size_t n = build_frame(buffer, FIXED_MTU, 0);
    const long pos = find_frame(buffer, n, 0.3 * AMPLITUDE);
    if (n != 776 || pos != 544) return 1;
    FILE *points = fopen("constellation.cf32", "wb");
    if (!points) return 2;
    int status = decode_payload_qpsk(buffer, n, pos, FIXED_PAYLOAD,
                                     sizeof(FIXED_PAYLOAD), points);
    if (fclose(points) || status) return 3;
    printf("QPSK: n=%zu, sync=%ld, payload=AA 55 FF 00\n", n, pos);
    if (build_frame(buffer, FIXED_MTU, 1) != n ||
        find_frame(buffer, n, 0.3 * AMPLITUDE) != -1) return 4;
    MUTE_MODE = MUTE_SYMBOL;
    if (build_frame(buffer, FIXED_MTU, 0) != n) return 5;
    size_t empty = 0;
    for (size_t i = (size_t)pos + SYNC_LEN * SPS; i < n; i += SPS)
        empty += buffer[2 * i] == 0 && buffer[2 * i + 1] == 0;
    printf("Muted symbols: %zu / 16. Silent frame rejected.\n", empty);
    return empty == 8 ? 0 : 6;
}

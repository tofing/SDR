#include "../src/frames/bpsk.h"

static int check_text(const char *message, size_t expected_samples)
{
    float buffer[2 * 1920] = {0};
    char decoded[64] = {0};
    const size_t n = build_frame(message, buffer, 1920);
    const long pos = find_frame(buffer, n, 0.3);
    if (n != expected_samples || pos != 512) return 1;
    if (decode_payload(buffer, n, pos, decoded, sizeof(decoded)) ||
        strcmp(decoded, message)) return 2;
    printf("BPSK: bytes=%zu, samples=%zu, sync=%ld, text=%s, CRC OK\n",
           strlen(message), n, pos, decoded);

    if (!decode_payload(buffer, n - 1, pos, decoded, sizeof(decoded))) return 3;
    // Меняем знак первого символа текста, сохраняя исходную CRC.
    const size_t start = (size_t)pos + (SYNC_LEN + 32) * SPS;
    for (size_t i = 2 * start; i < 2 * (start + SPS); ++i)
        buffer[i] = -buffer[i];
    if (!decode_payload(buffer, n, pos, decoded, sizeof(decoded))) return 4;
    puts("CRC rejected the modified message. Truncated frame rejected.");
    return 0;
}

int main(void)
{
    int status = check_text("HELLO", 1448);
    if (status) return status;
    return check_text(u8"СДР-15", 1704);
}

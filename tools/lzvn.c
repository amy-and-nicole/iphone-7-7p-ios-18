// Minimal `lzvn -d in out` / `lzvn -e in out` on a RAW LZVN stream (no bvx header), matching the tool the SEP
// recipe uses. Wraps Apple lzfse's lzvn_decode_buffer / lzvn_encode_buffer. Built against lzfse 1.0 objects.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

size_t lzvn_encode_buffer(void *dst, size_t dst_size, const void *src, size_t src_size, void *work);
size_t lzvn_encode_scratch_size(void);

// lzvn 1.0 ships only the state-machine decoder (lzvn_decode_buffer is declared but never defined), so drive it.
typedef struct {
    const unsigned char *src, *src_end;
    unsigned char *dst, *dst_begin, *dst_end, *dst_current;
    size_t L, M, D;
    long d_prev;
    int end_of_stream;
} lzvn_decoder_state;
void lzvn_decode(lzvn_decoder_state *state);

static size_t lzvn_decode_buffer(void *dst, size_t dst_size, const void *src, size_t src_size) {
    lzvn_decoder_state s;
    memset(&s, 0, sizeof s);
    s.src = src; s.src_end = (const unsigned char *)src + src_size;
    s.dst = s.dst_begin = s.dst_current = dst;
    s.dst_end = (unsigned char *)dst + dst_size;
    lzvn_decode(&s);
    return (size_t)(s.dst - (unsigned char *)dst);   // bytes written
}

static unsigned char *slurp(const char *p, size_t *n) {
    FILE *f = fopen(p, "rb");
    if (!f) { perror(p); exit(1); }
    fseek(f, 0, SEEK_END); long l = ftell(f); fseek(f, 0, SEEK_SET);
    unsigned char *b = malloc(l);
    if (fread(b, 1, l, f) != (size_t)l) { perror("read"); exit(1); }
    fclose(f); *n = l; return b;
}
static void spit(const char *p, const unsigned char *b, size_t n) {
    FILE *f = fopen(p, "wb");
    if (!f || fwrite(b, 1, n, f) != n || fclose(f)) { perror(p); exit(1); }
}

int main(int argc, char **argv) {
    if (argc != 4 || argv[1][0] != '-' || (argv[1][1] != 'd' && argv[1][1] != 'e')) {
        fprintf(stderr, "usage: lzvn -d|-e <in> <out>\n"); return 2;
    }
    size_t sn; unsigned char *src = slurp(argv[2], &sn);
    if (argv[1][1] == 'd') {
        // SEP decompresses to tens of MB at most; grow the output buffer until it isn't filled to the brim.
        size_t cap = sn * 8 + (64 << 20);
        for (;;) {
            unsigned char *dst = malloc(cap);
            size_t out = lzvn_decode_buffer(dst, cap, src, sn);
            if (out == 0) { fprintf(stderr, "lzvn: decode failed\n"); return 1; }
            if (out < cap) { spit(argv[3], dst, out); fprintf(stderr, "lzvn: decoded %zu -> %zu\n", sn, out); return 0; }
            free(dst); cap *= 2;   // output filled the buffer: it may be truncated, retry bigger
        }
    } else {
        size_t cap = sn + (sn >> 1) + (1 << 16);
        unsigned char *dst = malloc(cap);
        void *work = malloc(lzvn_encode_scratch_size());
        size_t out = lzvn_encode_buffer(dst, cap, src, sn, work);
        if (out == 0) { fprintf(stderr, "lzvn: encode failed\n"); return 1; }
        spit(argv[3], dst, out); fprintf(stderr, "lzvn: encoded %zu -> %zu\n", sn, out); return 0;
    }
}

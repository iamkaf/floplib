/* pack/opusenc.c: pack/opus.h as a program, which pack/sounds.py runs to
   code a recording (it builds it into build/tools/opusenc): a recording's
   16-bit mono samples on its input, its stream on its output.

       opusenc RATE KBPS LOOP < samples > stream     LOOP: the frame it loops from, or -1

   cc -O2 floplib/pack/opusenc.c -o opusenc */
#include "opus.h"

int main(int argc, char **argv)
{
    long long rate, kbps, loop;
    mk_buf in = { 0 }, out = { 0 };
    char chunk[65536];
    size_t got;
    mk_who = "opusenc";
    if (argc != 4 || !mk_int(argv[1], &rate) || !mk_int(argv[2], &kbps) || !mk_int(argv[3], &loop) || rate < 4000
        || rate > 96000 || kbps < 6 || kbps > 255)
        mk_die("usage: opusenc RATE KBPS LOOP < samples > stream");
#ifdef _WIN32
    _setmode(_fileno(stdin), _O_BINARY), _setmode(_fileno(stdout), _O_BINARY);
#endif
    while ((got = fread(chunk, 1, sizeof chunk, stdin)) > 0)
        mk_put(&in, chunk, got);
    if (in.n < 2 || in.n / 2 > 1u << 24 || (loop >= 0 && (uint64_t)loop >= in.n / 2))
        mk_die("1 to %u samples, and a loop within them", 1u << 24);
    opus_stream(&out, (const int16_t *)in.b, (uint32_t)(in.n / 2), (uint32_t)rate, loop >= 0, loop >= 0 ? (uint32_t)loop : 0,
                (int)kbps);
    fwrite(out.b, 1, out.n, stdout);
    return 0;
}

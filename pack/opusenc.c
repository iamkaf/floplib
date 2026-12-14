/* pack/opusenc.c: pack/opus.h and pack/pick.h as a program, which
   pack/sounds.py runs to code a recording (it builds it into
   build/tools/opusenc): a recording's 16-bit mono samples on its input,
   its stream on its output.

       opusenc RATE KBPS LOOP [PICK] < samples > stream     LOOP: the frame it loops from, or -1

   PICK kbps codes it as accurate as Opus at KBPS, in the fewest bytes
   (pack/pick.h); PICK like, as accurate as the samples that follow the
   recording's on the input, as many again: another coding of it, decoded;
   if no Opus is as accurate as that, it says so and fails.

   cc -O2 floplib/pack/opusenc.c -o opusenc */
#include "pick.h"

int main(int argc, char **argv)
{
    long long rate, kbps, loop;
    mk_buf in = { 0 }, out = { 0 };
    char chunk[65536];
    size_t got, n;
    int pick = argc == 5 ? !strcmp(argv[4], "kbps") ? 1 : !strcmp(argv[4], "like") ? 2 : -1 : 0;
    mk_who = "opusenc";
    if ((argc != 4 && argc != 5) || pick < 0 || !mk_int(argv[1], &rate) || !mk_int(argv[2], &kbps) || !mk_int(argv[3], &loop)
        || rate < 4000 || rate > 96000 || kbps < 6 || kbps > 255)
        mk_die("usage: opusenc RATE KBPS LOOP [kbps|like] < samples > stream");
#ifdef _WIN32
    _setmode(_fileno(stdin), _O_BINARY), _setmode(_fileno(stdout), _O_BINARY);
#endif
    while ((got = fread(chunk, 1, sizeof chunk, stdin)) > 0)
        mk_put(&in, chunk, got);
    n = in.n / (pick == 2 ? 4 : 2);
    if (n < 1 || n > 1u << 24 || in.n != n * (pick == 2 ? 4 : 2) || (loop >= 0 && (uint64_t)loop >= n))
        mk_die("1 to %u samples (twice, to match like), and a loop within them", 1u << 24);
    const int16_t *x = (const int16_t *)in.b;
    uint32_t from = loop >= 0 ? (uint32_t)loop : 0;
    if (!pick)
        opus_stream(&out, x, (uint32_t)n, (uint32_t)rate, loop >= 0, from, (int)kbps);
    else if (!pick_stream(&out, x, (uint32_t)n, (uint32_t)rate, loop >= 0, from, (int)kbps, pick == 2 ? x + n : 0))
        mk_die("no Opus here is as accurate as like");
    fwrite(out.b, 1, out.n, stdout);
    return 0;
}

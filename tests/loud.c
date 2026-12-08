/* tests/loud.c: the meter (tools/loud/loud.h) against what BS.1770 says a
   sound must read: a 997 Hz sine at -20 dBFS, mono, reads -23.0 LUFS
   (a full-scale sine reads -3.01); in both channels of a stereo sound,
   3 dB louder; at 44.1 kHz as at 48; and its peak is -20 dBFS. A rest
   between two blasts is gated out. Prints a line, exits 1 on a miss. */
#include "../tools/loud/loud.h"

static int16_t buf[48000 * 20 * 2];

static int near(const char *what, double got, double want, double by)
{
    if (fabs(got - want) <= by)
        return 0;
    fprintf(stderr, "tests/loud: %s reads %.3f, not %.3f\n", what, got, want);
    return 1;
}

static long sine(double rate, int channels, double secs, double db)
{
    long n = (long)(rate * secs);
    for (long i = 0; i < n; i++)
        for (int c = 0; c < channels; c++)
            buf[i * channels + c] = (int16_t)lrint(32767 * pow(10, db / 20) * sin(2 * M_PI * 997 * i / rate));
    return n;
}

int main(void)
{
    struct loud m;
    int bad = 0;
    long n;

    loud_measure(buf, sine(48000, 1, 10, -20), 1, 48000, &m);
    bad |= near("a mono sine at 48 kHz", m.lufs, -23.01, 0.05) | near("its peak", m.peak, -20, 0.05);
    bad |= near("its loudest 400 ms", m.mmax, -23.01, 0.05);
    loud_measure(buf, sine(44100, 1, 10, -20), 1, 44100, &m);
    bad |= near("a mono sine at 44.1 kHz", m.lufs, -23.01, 0.05);
    loud_measure(buf, sine(48000, 2, 10, -20), 2, 48000, &m);
    bad |= near("a stereo sine", m.lufs, -20.0, 0.05);
    n = sine(48000, 1, 4, -20);                 /* 4 s of it, 8 of silence, 4 more */
    for (long i = 0; i < 48000 * 8; i++)
        buf[n + i] = 0;
    for (long i = 0; i < n; i++)
        buf[n + 48000 * 8 + i] = buf[i];
    loud_measure(buf, 2 * n + 48000 * 8, 1, 48000, &m);
    bad |= near("a sine with a rest", m.lufs, -23.2, 0.1);   /* the blocks across its edges count, half full */
    if (!bad)
        printf("tests/loud: the meter reads BS.1770's sines\n");
    return bad;
}

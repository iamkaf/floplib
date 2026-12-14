/* sound/opus.h: Opus for the core: packets decoded by libopus's CELT layer,
   fixed point (opus/, pinned by opus/pin), in integers, the same from gcc
   and clang, freestanding; and streams of them as pack/sounds.c keeps
   them, read a frame at a time, from any frame.

   CELT alone, not the whole of Opus: CELT is the part made for music and
   effects, full band at 48 kHz, with short blocks for a sudden attack.
   SILK, Opus's other part, codes speech under 8 kHz and only beats CELT
   on speech at under about 24 kbps; leaving it out takes about 40 KB of
   code off the disk (the decoder is about 47 KB of code, 31 KB packed,
   without libopus's loss concealment, which a stream never needs).
   A packet here is a whole Opus packet, so any Opus decoder plays it, but
   only CELT's (a TOC byte's config 16 to 31) of one 20 ms frame (frame
   count code 0) are taken; anything else is silence.

   A stream is what pack/sounds.c makes of a recording: its packets one
   after another, each its length (one byte under 252; else two, as
   Opus's own packets give a frame's length: 252 + (n & 3), then (n - 252)
   >> 2) and its bytes, OP_FRAMES frames each. Decoded, it lags what was
   coded by OP_DELAY frames, which op_seek skips: frame 0 of a stream is
   the recording's first. A seek starts the decoder again OP_PREROLL
   packets early, so what it decodes is what it decoded the first time
   through, near enough to hear no seam.

   The decoder's state holds a pointer (to libopus's tables), so it lives
   apart from what a game hashes; a stream's place (struct op_play) holds
   none, and is hashed. Its scratch is 16 KB of opus.c's own (libopus's
   pseudo-stack), not the stack, so a core's stack frames stay small and
   fixed, as a Windows shell needs; so only one thread decodes at a time,
   as a core's sound does. */

#ifndef OPUS_H
#define OPUS_H

#include <stdint.h>

#define OP_RATE    48000               /* what a stream is decoded at */
#define OP_FRAMES  960                 /* a packet's frames: 20 ms */
#define OP_DELAY   120                 /* the coder's delay, frames */
#define OP_PREROLL 3                   /* packets decoded and thrown away before a seek's */
#define OP_MOST    1275                /* the longest packet, bytes */

/* the decoder for 1 or 2 channels: libopus's, 9.2 KB mono and 17.9 KB stereo */
#define OP_STATE(ch) (128 + (ch) * 8720 + 336)
struct op_dec1 { int64_t st[OP_STATE(1) / 8]; };
struct op_dec2 { int64_t st[OP_STATE(2) / 8]; };

/* d (a struct op_dec1 for 1 channel, op_dec2 for 2) made new: 0, or -1 */
int op_init(void *d, int channels);
/* Packet p of n bytes into OP_FRAMES frames of pcm, interleaved: 0, or -1
   if it is not one this decodes, when pcm is silent. Any bytes at all
   are safe. A packet of a byte or none after its TOC, which Opus takes
   for a lost one, is silence too: the loss concealment is left out, as a
   stream from the data file is never missing a packet (libopus's encoder
   never makes one so short). */
int op_decode(void *d, const uint8_t *p, uint32_t n, int16_t *pcm);

/* A stream of packets bytes at p, read whole within n: the bytes it takes,
   or 0 if it runs past n or a packet is not one op_decode takes. */
uint32_t op_check(const uint8_t *p, uint32_t n, uint32_t packets, int channels);
/* the packets of a stream of frames */
static inline uint32_t op_packets(uint32_t frames) { return (frames + OP_DELAY + OP_FRAMES - 1) / OP_FRAMES; }

/* Where a stream is played: the packet decoded last, and what is left of it. */
struct op_play {
    uint32_t off;                      /* the next packet's offset, from the stream's start */
    uint32_t pkt;                      /* its number */
    uint16_t at, ch;                   /* the next frame of buf; channels */
    int16_t buf[OP_FRAMES * 2];
};
/* Stream p (op_check'd, of packets packets, ch channels) to play from its
   frame f on, by decoder d: decoded from OP_PREROLL packets before. */
void op_seek(struct op_play *s, void *d, const uint8_t *p, uint32_t packets, int ch, uint32_t f);
/* the next packet decoded into s->buf: past the last, silence */
void op_more(struct op_play *s, void *d, const uint8_t *p, uint32_t packets);
/* the next frame: its left (or only) side, and its right into *right if stereo and right is not 0 */
static inline int16_t op_next(struct op_play *s, void *d, const uint8_t *p, uint32_t packets, int16_t *right)
{
    int16_t x;
    if (s->at >= OP_FRAMES)
        op_more(s, d, p, packets);
    x = s->buf[s->at * s->ch];
    if (s->ch == 2 && right)
        *right = s->buf[s->at * 2 + 1];
    s->at++;
    return x;
}

#endif

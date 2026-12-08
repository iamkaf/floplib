/* place.h: the world the renderer draws, as the renderer sees it: the
   ramps it names, the sky, and a world record a game may use as it is.

   The renderer reads the world now through `place` (game.h), a pointer
   the game's render-game.h declares, to a struct with at least the
   fields of struct rd_place below, by those names: a game with a world
   record of its own (more fields, in any order) points `place` at it; a
   game with none uses struct rd_place.

   The rules:
   - The ramps are slots, RP_*: every look fills each one, so a renderer
     names a ramp, never a colour. A game's own ramps follow RP_RING, up
     to FR_RAMPS.
   - A ramp in `glow` gives light: draw.h does not shade it and fogs it
     half as much, so windows and lamps read from far off.
   - The sun is a heading and an elevation, as view.h measures them. A
     face's light is `shade` from the sky, scaled from all of it facing up
     to none facing down, plus up to 255 - shade from the sun by Lambert's
     law.
   - The finish, look.flat (frame.h): 0 the soft finish; 1 the hard one:
     hard light, a lit side in one of two flat tones (draw.c), haze that
     is half at `haze` and pales towards look.haze, cast shadows from a
     sun that does not move; 2 is 1 with the open ground laid in slabs.
   - Fog grows from 0 at the eye to full at `far` (draw.c), the same for
     ground and things, and takes the colour of the sky behind each pixel
     (sky.c): far land fades into the sky over it, and into the sun's glow
     towards the sun. Beyond `far` nothing need be drawn.
   - The sky (sky.c) is `sky`: a gradient on RP_SKY by elevation, the
     sun's glow added round where the sun is, stars, and up to two bodies.
     Its bands lie parallel to the horizon whatever the pitch; the sun,
     stars and bodies hang at fixed directions. Angles are view.h's.
   - `city` 1 is a town of the hard finish: its streets cut the ground
     wider (terrain.c), its cards cast (game.h's RD_CARDS), its water is
     the game's (RD_WATER), and its shadows are made with it (shadow.c). */

#ifndef RD_PLACE_H
#define RD_PLACE_H

#include "../base/fix.h"
#include "frame.h"

enum {
    RP_SKY,                            /* zenith (0) to horizon (255) */
    RP_GROUND,                         /* the ground's kinds, in order (terrain.c's ramp_of) */
    RP_GRASS = RP_GROUND,
    RP_ROCK,
    RP_PATH,
    RP_WALL,                           /* things: walls, */
    RP_WALL2,                          /* a second wall colour, */
    RP_ROOF,
    RP_STONE,                          /* footings and posts, */
    RP_RUIN,                           /* and older stone */
    RP_LIGHT,                          /* a lit window or lamp */
    RP_STAR,                           /* dim to bright; only its entries show, never a mix */
    RP_BODY,                           /* a planet or moon: night side to lit */
    RP_RING,                           /* its rings: dark to bright */
};

/* A planet or moon. The light falls on it from `light`, a direction on the
   picture, so it can be lit as a painter would and not only by the sun. */
struct body {
    uint16_t yaw;                      /* where it hangs: its heading */
    int16_t  up;                       /* and its elevation */
    uint16_t size;                     /* its radius, 1/65536 turn; 0: none */
    uint8_t  light;                    /* where its light comes from, 1/256 turn clockwise from up */
    uint8_t  phase;                    /* 0 lit face on .. 64 half .. 128 dark */
    uint8_t  bands;                    /* stripes along its rings' plane, 0 for none */
    uint8_t  ring_in, ring_out;        /* the rings' radii, 1/16 of its own; 0: none */
    uint8_t  ring_tilt;                /* 0 edge on .. 255 face on */
    int8_t   ring_roll;                /* how far the rings turn on the picture, 1/256 turn */
};

/* A ring across the sky (sky.c): a band round the world, far above it,
   in a plane through its centre that stands off the zenith by `lat`, so
   that from the ground it is an arch from horizon to horizon, wide
   overhead and thin where it goes down far off. It is a slab: its face,
   lit, panelled, with its rim outside, and under it the wall round its
   inside, in shadow, crossed by struts. */
struct arch {
    uint16_t yaw;                      /* the heading it runs along */
    int16_t  lat;                      /* how far its plane leans off upright, 1/65536 turn */
    uint16_t far;                      /* its radius, 1/256 of the world's: 0 none */
    uint16_t wide;                     /* its half width, 1/256 of the world's radius */
    uint16_t deep;                     /* its thickness, the same: the wall the eye sees under its face */
    uint8_t  ramp;                     /* the ramp it is drawn in, dark to bright */
    uint8_t  ribs;                     /* the struts' spacing, 1/1024 of the world's radius; 0 none */
    uint8_t  dither;                   /* 1: the sky dithered between its entries by the
                                          picture's pattern, on the flat finish too */
};

struct sky {
    uint8_t  top, low;                 /* RP_SKY's level at the zenith and at the horizon */
    uint16_t climb;                    /* the elevation where the horizon's colour is gone */
    uint8_t  glow;                     /* the levels the sun adds where it is */
    uint8_t  bands;                    /* 0 smooth .. 15: flat bands, dithered only where they meet */
    uint16_t wide, high;               /* the glow halves this far round and this far up */
    uint8_t  stars;                    /* how many, in eights, over the whole sky */
    uint8_t  dark;                     /* they show only where the sky's level is below this */
    uint8_t  clouds;                   /* streaks of cloud low in the sky: 0 none .. 255 overcast */
    uint16_t cloud_up;                 /* how high they reach */
    uint8_t  cloud;                    /* their level on RP_SKY, before the sun's glow */
    struct body body[2];
    struct arch arch;
};

/* What the renderer reads of the world now: a game's record has these
   fields by these names, or is this. */
struct rd_place {
    struct look look;
    uint16_t glow;                     /* bit r: ramp r gives light */
    uint32_t sun_yaw;                  /* the sun's heading, 1/65536 turn */
    int32_t  sun_up;                   /* its elevation, 1/65536 turn */
    uint8_t  shade;                    /* the level of level ground the sun misses */
    int32_t  far;                      /* the draw distance, Q12 metres */
    struct sky sky;
    uint32_t seed;                     /* the stars' places */
    int32_t  haze;                     /* with look.flat: fog is half at this distance, Q12 metres */
    uint8_t  city;                     /* 1: a town of the hard finish (above) */
};

#endif

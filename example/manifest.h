/* manifest.h: the example game's choices, which floplib's shells and the
   core include before floplib.h. */
#define GAME_NAME     "floplib example"   /* the window's title */
#define GAME_ID       "flexample"         /* the window's class; the save's folder under ~/.local/share */
#define GAME_DATA     "EXAMPLE.DAT"       /* the data file, beside the executables (../pack/pack) */
#define GAME_SAVE     "EXAMPLE.SAV"       /* GAME_DATA's name with .SAV */
#define GAME_LINUX    "EXAMPLE.COM"       /* the executables */
#define GAME_WINDOWS  "EXAMPLE.EXE"
#define GAME_ENV      "EXAMPLE"           /* EXAMPLE_READ_RATE, and so on */
#define GAME_SECTIONS "sections"          /* what the data file holds, in order (../pack/datafile.py) */
#define GAME_CHECK    "check/game.py"     /* what it gives floplib's check (../check/runner.py) */

#define GAME_W        320                 /* the picture */
#define GAME_H        180
#define GAME_HZ       60                  /* ticks a second */
#define GAME_RATE     48000               /* sample frames a second */
#define GAME_CHANNELS 2                   /* stereo */
#define GAME_HAPTICS  1                   /* a haptic waveform, on a DualSense (core.c) */
#define GAME_TOUCH    "stick arrows; button Space 'Chime'; button Enter 'Knock'"   /* a phone's controls (web/) */
/* GAME_TIME 1: the core keeps time to its sound (floplib.h's flop_time).
   The example does not; tests/clock builds it so. */
/* GAME_GAIN -3.5: the dB the shells turn the sound by, so the game is as
   loud as the others (base/gain.h; tools/loud/mix says what to set). The
   example sets none; tests/gain builds it at -6. */

/* sound/sfx.h's sizes are its own unless set here: SFX_VOICES (32 sounds
   at once), SFX_LAYERS (8 to a recipe) and SFX_ROOM (1, a room's echo,
   about 80 KB of state; 0 leaves it out). */

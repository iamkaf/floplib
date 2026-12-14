/* tests/whole.c's manifest, which every file of its build includes
   first: RD_WHOLE's sizes, or RD_W by RD_H fixed. */
#define GAME_NAME     "whole"
#define GAME_ID       "whole"
#define GAME_DATA     "WHOLE.DAT"
#define GAME_SAVE     "WHOLE.SAV"
#define GAME_LINUX    "WHOLE.COM"
#define GAME_WINDOWS  "WHOLE.EXE"
#define GAME_ENV      "WHOLE"
#ifdef RD_WHOLE
#define GAME_W        360
#define GAME_H        640
#define GAME_MAX_W    640
#define GAME_MAX_H    960
#else
#define GAME_W        RD_W
#define GAME_H        RD_H
#endif
#define GAME_HZ       60
#define GAME_RATE     48000
#define GAME_CHANNELS 2

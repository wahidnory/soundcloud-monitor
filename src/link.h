#pragma once
// The Bluetooth link to helper/media_remote.py on the computer. The helper
// connects, writes what plays as one JSON object per write, and listens for
// one-byte commands. No pairing: the link carries a track title and
// play/pause, nothing private.
//
//   helper → board (RX): {"t":"Title","a":"Artist","s":1,"p":63,"d":241,"v":55}
//       s  0 nothing plays, 1 playing, 2 paused
//       p  position, seconds        d  duration, seconds (0 = unknown)
//       v  system volume, percent (-1 = unknown)
//   board → helper (TX, notify): 'P' play/pause, 'N' next, 'B' previous,
//       '+' / '-' volume up / down
#include <stdint.h>

#define LINK_NAME         "Media Remote"
#define LINK_SERVICE_UUID "7a1d0001-5c3b-4f0e-9d2a-6b8e4c1f0a55"
#define LINK_RX_UUID      "7a1d0002-5c3b-4f0e-9d2a-6b8e4c1f0a55"
#define LINK_TX_UUID      "7a1d0003-5c3b-4f0e-9d2a-6b8e4c1f0a55"

enum PlayState { PLAY_NONE = 0, PLAY_PLAYING = 1, PLAY_PAUSED = 2 };

struct NowPlaying {
    char      title[96];
    char      artist[64];
    PlayState state;
    int32_t   position_s;
    int32_t   duration_s;   // 0 = unknown
    int       volume;       // percent, -1 = unknown
};

void link_begin(void);
bool link_connected(void);

// True once per write from the helper that parsed; fills `out`.
bool link_take(NowPlaying* out);

// Send a command to the helper (dropped when nothing is connected).
void link_send(char command);

// What runs beside the Wi-Fi of bringup/wifi's server. One command per line on TCP port 5002:
//   START <idle|read|write> <quiet|search>  what the card does and whether Bluetooth searches, until
//                                           STOP. Restarts the video first. Answers "GO".
//   KEYBOARD <off|on|ask> <us> <skips>      off: away. on: connected, not asked anything. ask: also
//                                           asked for its name. us: the connection's interval, 0
//                                           to leave it; skips: turns the keyboard may skip.
//                                           Answers "GO" when it is so.
//   SHARE <mode>                            how the C6 shares its radio, a share_mode_t of share.h.
//                                           Answers "GO".
//   STOP                                    prints the measurements in the log and answers
//                                           "DONE <ok|failed> <card's MB/s>".
//   END                                     deletes the card's file. Answers "DONE ok" or "failed".
// Reading also checks every byte, so its speed is lower than in bringup/sd-video.
#pragma once

#include <stdbool.h>

// Mounts the card and writes the file to be read. After picture_start(), which feeds the card.
bool cases_prepare(void);

// Obeys the commands in a task of its own. `keyboard` tells whether there is one to check.
bool cases_start(bool keyboard);

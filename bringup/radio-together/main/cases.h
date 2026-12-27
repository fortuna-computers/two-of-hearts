// What runs beside the Wi-Fi of bringup/wifi's server. One command per line on TCP port 5002:
//   START <idle|read|write> <quiet|search>  what the card does and whether Bluetooth searches, until
//                                           STOP. Restarts the video first. Answers "GO".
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

// The Nano's side of the speed test. One command per line on TCP port 5000:
//   TABLE                              answers "TABLE <crc32 in hex>"
//   RUN <send|receive|both> <seconds>  the direction is the Nano's. Answers "GO"; the PC then
//                                      connects to port 5001 and the data flows. Each sender stops
//                                      by the clock and closes its half. At the end, answers
//                                      "DONE <sent> <received> <wrong>", in bytes.
// Anything that goes wrong is answered with "FAILED <what>".
#pragma once

// Returns only if it can't listen.
void server_run(void);

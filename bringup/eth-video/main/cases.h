// Measuring the video at the PC's request, beside the speed test (../../wifi/main/server.h). One
// command per line on TCP port 5002:
//   START  restarts the video, in case the picture was shifted, and begins to measure it.
//          Answers "GO"
//   STOP   ends the measurement and prints it. Answers "DONE ok" or "DONE failed"
//   SHAPES shows a picture for the eye (shapes.h) in place of the noise. Answers "GO"
#pragma once

// Returns only on a failure.
void cases_run(void);

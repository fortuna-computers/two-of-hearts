// A Bluetooth keyboard that stays connected during the measurements. It is asked for its name ten
// times a second, which shows without hands whether the link holds and how long an answer takes.
#pragma once

#include <stdbool.h>
#include <stdint.h>

// After link_start(). Takes the keyboard paired by an earlier run, or else pairs one; its keys are
// kept. Waits a minute for each, in turns, four times; then gives up: false.
bool keyboard_connect(void);

// Reads the keys and asks for the name, for ever. For the main task, as all of link.h.
void keyboard_follow(void);

typedef struct {
    bool connected;         // at the end
    int losses;             // connections that fell
    int answers;
    int failures;           // questions that ended in an error
    int64_t total_us;       // of all the answers
    int64_t worst_us;
    int pressed;            // keys
    int heard;              // advertisements, during a search
} keyboard_stats_t;

// From another task than the main one. With `search`, also looks for other devices all the time, as
// the OS does when it wants a keyboard.
bool keyboard_begin_measure(bool search);
keyboard_stats_t keyboard_end_measure(void);

// Prints the measurement. False if the keyboard was not there all the time.
bool keyboard_report(const keyboard_stats_t *stats);

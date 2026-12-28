// A Bluetooth keyboard that stays connected during the measurements. It is asked for its name ten
// times a second, which shows without hands whether the link holds and how long an answer takes.
#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    bool connected;         // or else away, with the radio not even waiting for it
    bool asked;             // for its name, ten times a second
    int interval_us;        // a multiple of 1250, between two turns of the connection; 0: as it is
    int skips;              // turns the keyboard may skip, with an interval
} keyboard_setup_t;

// After link_start(). Takes the keyboard paired by an earlier run, or else pairs one; its keys are
// kept. Waits a minute for each, in turns, four times; then gives up: false.
bool keyboard_connect(void);

// Reads the keys and asks for the name, for ever, and obeys keyboard_set(). For the main task, as all of link.h.
void keyboard_follow(void);

// From another task than the main one, during keyboard_follow(). Waits until it is done; a keyboard
// that was away needs a key pressed. At the start it is connected and asked.
bool keyboard_set(const keyboard_setup_t *setup);

typedef struct {
    bool wanted;            // connected, by keyboard_set()
    bool asked;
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

// Prints the measurement. False if a wanted keyboard was not there all the time.
bool keyboard_report(const keyboard_stats_t *stats);

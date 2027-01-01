/* base2h, our C library for the programs written for this system: it knows what each thing is, such as a folder or a
 * program. Each group has its header: doc/developer/. Results come through pointers, and what can fail returns an
 * Error, whose words are res2h_error_text. */
#ifndef BASE2H_H
#define BASE2H_H

#include "bluetooth.h"
#include "clock.h"
#include "communication.h"
#include "folder.h"
#include "keyboard.h"
#include "log.h"
#include "mouse.h"
#include "network.h"
#include "power.h"
#include "process.h"
#include "program.h"
#include "pty.h"
#include "random.h"
#include "settings.h"
#include "signal.h"
#include "sound.h"
#include "thread.h"
#include "wifi.h"

#endif

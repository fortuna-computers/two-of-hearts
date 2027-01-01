/* How much memory the kernel and kshell may use in the emulator of `make test-small`: about what a
 * small microcontroller, such as a Pico 2 with its 520 KB, could give them.
 * Only plain numbers, and no includes. Full description: doc/internals/platform.md */
#ifndef PLATFORM_LIMITS_H
#define PLATFORM_LIMITS_H

/* ---- Buffers ---- */

#define LOG_SIZE (4 * 1024)           /* the newest lines of the log; a power of two */
#define KSHELL_OUTPUT_SIZE (4 * 1024) /* the output of one command; whole KB */
#define KSHELL_PROBLEMS_SIZE 512      /* what "check" tells of one driver or module */
#define KSHELL_HISTORY_LINES 4        /* the commands that kshell remembers, 256 bytes each */
#define KSHELL_THREADS 24             /* the most that a command of kshell lists */
#define KSHELL_PROGRAMS 16            /* the same */
#define PC_LINK_READ_SIZE 512         /* what the PC link takes from the cable at once */
#define EXACT_DATES 32                /* the changed files of cards whose exact date is kept */
#define STREAM_QUEUE_SIZE 512         /* of a stream in memory, unless its creator says */
#define ARGUMENTS_SIZE 1024           /* the arguments of a program, in its stack, with env and folder */
#define COPY_BUFFER_SIZE (4 * 1024)   /* what a copy of a file reads at once; from the heap, one for each copy */

/* ---- Sound ---- */

#define AUDIO_VOICES 8 /* a note takes one, or two if its instrument is double */
#define AUDIO_SAMPLE_STREAMS 2 /* of /dev/audio/data at once, those that only play to their end too */
#define AUDIO_BUFFER_MS 200 /* what each of them holds; at least 20 */
#define AUDIO_MIDI_STREAMS 2 /* of /dev/audio/midi at once */
#define AUDIO_MIDI_QUEUE_SIZE 1024 /* bytes that each of them holds */

/* ---- Threads ----
 * The most that each stack used on the Nano (2026-12-28), times 1.5, in whole KB and at least 2.
 * Before measuring: kshell by hand and from a script, the PC link, the card unmounted, mounted
 * and saved, and the drivers restarted. The emulator can't show that a stack is too small: Linux
 * gives each thread 256 KB, whatever it asks for. */

#define AUDIO_STACK_SIZE (2 * 1024)        /* 984, without a fault of the driver */
#define BLUETOOTH_STACK_SIZE (4 * 1024)    /* 804 with nothing paired; a write to the NVRAM not measured */
#define DRIVERS_STACK_SIZE (2 * 1024)      /* used 1320 bytes */
#define FIRST_PROGRAM_STACK_SIZE (8 * 1024) /* the thread that starts init, and then ends; not measured */
#define FS_STACK_SIZE (4 * 1024)           /* 2608 */
#define INPUT_STACK_SIZE (2 * 1024)        /* 392 idle, on the Nano without a keyboard */
#define KSHELL_STACK_SIZE (2 * 1024)       /* 1152, with a screen */
#define KSHELL_WORK_STACK_SIZE (7 * 1024)  /* 4528, with a screen; the thread that runs the commands */
#define LOG_STACK_SIZE (2 * 1024)          /* 512 */
#define NET_CLOCK_STACK_SIZE (8 * 1024)     /* not measured with these limits; only once there is an address */
#define NET_STACK_SIZE (2 * 1024)          /* not measured; only from the first connection on */
#define NET_WIFI_STACK_SIZE (8 * 1024)     /* not measured with these limits; it saves too. Only with a Wi-Fi device */
#define PC_LINK_STACK_SIZE (2 * 1024)      /* 632 */
#define PC_LINK_WORK_STACK_SIZE (8 * 1024) /* 5048; an action may start drivers */
#define PC_LINK_WORK_THREADS 1             /* that carry out the requests of the PC, from the start */
#define PC_LINK_WORK_THREADS_MAX 4         /* more are created when all are busy; they stay */
#define PROCESS_STACK_SIZE (2 * 1024)      /* not measured; the thread that ends programs by force */
#define PROGRAM_STACK_SIZE (8 * 1024)      /* a program's main thread; not measured */
#define SCREEN_STACK_SIZE (2 * 1024)       /* 1256, with a screen (2026-12-31) */
#define SETTINGS_STACK_SIZE (7 * 1024)     /* 4616; it saves settings (measured 2026-12-30, on a card in memory) */
#define TIME_ZONE_STACK_SIZE (2 * 1024)    /* 808 */
#define THREAD_KERNEL_STACK_SIZE (20 * 1024) /* of each further thread of a program, for its calls */

/* ---- Programs ---- */

#define PROGRAM_MEMORY_FIRST (4 * 1024) /* the first piece of memory_more; the next ones double */

/* ---- Free memory ---- */

#define MEMORY_KEPT_FREE (16 * 1024) /* what /tmp, and other files and streams in memory, must leave */
#define MEMORY_WARNING (16 * 1024)   /* under this, "check" says so */

#endif

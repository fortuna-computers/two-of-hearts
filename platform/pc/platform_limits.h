/* How much memory the kernel and kshell may use on the emulator. The same as the Nano's, so
 * that what fits here fits there.
 * Only plain numbers, and no includes. Full description: doc/internals/platform.md */
#ifndef PLATFORM_LIMITS_H
#define PLATFORM_LIMITS_H

/* ---- Buffers ---- */

#define LOG_SIZE (64 * 1024)            /* the newest lines of the log; a power of two */
#define KSHELL_OUTPUT_SIZE (128 * 1024) /* the output of one command; whole KB */
#define KSHELL_PROBLEMS_SIZE 2048       /* what "check" tells of one driver or module */
#define KSHELL_HISTORY_LINES 16         /* the commands that kshell remembers, 256 bytes each */
#define KSHELL_THREADS 64               /* the most that a command of kshell lists */
#define KSHELL_PROGRAMS 64              /* the same */
#define PC_LINK_READ_SIZE 4096          /* what the PC link takes from the cable at once */
#define EXACT_DATES 512                 /* the changed files of cards whose exact date is kept */
#define STREAM_QUEUE_SIZE 4096          /* of a stream in memory, unless its creator says */
#define ARGUMENTS_SIZE (16 * 1024)      /* the arguments of a program, in its stack, with env and folder */
#define COPY_BUFFER_SIZE (64 * 1024)    /* what a copy of a file reads at once; from the heap, one for each copy */

/* ---- Sound ---- */

#define AUDIO_VOICES 32 /* a note takes one, or two if its instrument is double */
#define AUDIO_SAMPLE_STREAMS 8 /* of /dev/audio/data at once, those that only play to their end too */
#define AUDIO_BUFFER_MS 200 /* what each of them holds; at least 20 */
#define AUDIO_MIDI_STREAMS 8 /* of /dev/audio/midi at once */
#define AUDIO_MIDI_QUEUE_SIZE 1024 /* bytes that each of them holds */

/* ---- Threads ---- */

#define AUDIO_STACK_SIZE (4 * 1024)
#define BLUETOOTH_STACK_SIZE (4 * 1024)
#define DRIVERS_STACK_SIZE (8 * 1024)
#define FIRST_PROGRAM_STACK_SIZE (16 * 1024) /* the thread that starts init, and then ends */
#define FS_STACK_SIZE (8 * 1024)
#define INPUT_STACK_SIZE (4 * 1024)
#define KSHELL_STACK_SIZE (16 * 1024)
#define KSHELL_WORK_STACK_SIZE (16 * 1024) /* the thread that runs the commands */
#define LOG_STACK_SIZE (4 * 1024)
#define NET_CLOCK_STACK_SIZE (8 * 1024) /* the one that asks the internet for the time */
#define NET_STACK_SIZE (4 * 1024)
#define NET_WIFI_STACK_SIZE (8 * 1024)     /* the thread that joins Wi-Fi networks, and saves them */
#define PC_LINK_STACK_SIZE (16 * 1024)
#define PC_LINK_WORK_STACK_SIZE (16 * 1024) /* of each thread; an action may start drivers */
#define PC_LINK_WORK_THREADS 4              /* that carry out the requests of the PC, from the start */
#define PC_LINK_WORK_THREADS_MAX 32         /* more are created when all are busy; they stay */
#define PROCESS_STACK_SIZE (4 * 1024)       /* the thread that ends programs by force */
#define PROGRAM_STACK_SIZE (64 * 1024)      /* a program's main thread */
#define SCREEN_STACK_SIZE (4 * 1024)
#define SETTINGS_STACK_SIZE (8 * 1024)      /* the thread that saves the settings of modules */
#define TIME_ZONE_STACK_SIZE (4 * 1024)     /* the one that follows changes of the time zone */
#define THREAD_KERNEL_STACK_SIZE (20 * 1024) /* of each further thread of a program, for its calls */

/* ---- Programs ---- */

#define PROGRAM_MEMORY_FIRST (64 * 1024) /* the first piece of memory_more; the next ones double */

/* ---- Free memory ---- */

#define MEMORY_KEPT_FREE (2 * 1024 * 1024) /* what /tmp, and other files and streams in memory, must leave */
#define MEMORY_WARNING (1024 * 1024)       /* under this, "check" says so */

#endif

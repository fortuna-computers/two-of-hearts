/* Shared by the files of platform/pc (and test/pc) only. */
#ifndef PC_H
#define PC_H

#include <pthread.h>
#include <setjmp.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "devices/bluetooth.h"
#include "devices/disk.h"
#include "devices/keyboard.h"
#include "devices/mouse.h"
#include "devices/network.h"
#include "devices/nvram.h"
#include "devices/rtc.h"
#include "devices/graphics.h"
#include "devices/sound.h"
#include "devices/wifi.h"
#include "platform.h"

/* As much as the Nano has, so that running out can be tested. */
#define MEMORY_MB 32

/* Before any other call: keeps what a restart needs and the start time. */
void system_init(char **argv);

/* The first thread calls it once it knows that the emulator ends, with SIGTERM still blocked: from then on
 * platform_power_off sends none, and one that it had sent is gone. True: it was that SIGTERM that ended the wait. */
bool system_ending(void);

/* A kernel crash if this thread holds an irq_lock. */
void check_no_irq_lock(const char *call);

/* Makes the folder if needed and locks it for this emulator. NULL is the default one.
 * Ends the program with a message if it can't. */
void folder_open(const char *path);
const char *folder_path(void);

/* Replaces the file with this path whole: after true it survives a power cut, and before that
 * the old one or the new one is there, never a mix. False: errno says why. Two calls for the
 * same folder must not run at once. */
bool file_save(const char *path, const void *from, size_t size);

/* After true, the files created in this folder and removed from it survive a power cut. False:
 * errno says why. */
bool folder_sync(const char *path);

/* ---- The PC link's socket (link.c), besides the calls of platform.h ---- */

/* After folder_open. Ends the program with a message if it can't. */
void link_open(void);

/* For console_write: the same as link_write, but if the user has left it goes to the next one. */
void link_copy(const char *text, size_t size);

bool link_has_user(void);

/* Counts memory that doesn't come from mem_alloc towards the limit. False if it doesn't fit. */
bool memory_reserve(size_t size);
void memory_release(size_t size);

/* A fault of the processor, or an access that checks.c refused. */
typedef struct {
    int signal;
    uintptr_t address;     /* what it was reading or writing */
    uintptr_t instruction; /* where it was, 0 if unknown */
    uintptr_t stack;       /* its stack pointer, 0 if unknown */
    bool from_linux;       /* not an access: Linux itself couldn't go on, as when a signal finds no room */
    enum { ACCESS_UNKNOWN, ACCESS_READ, ACCESS_WRITE } access;
    bool refused; /* by checks.c: the processor would have allowed it */
} Fault;

/* Turns the processor's faults into the end of the program that made them (code.c), or into
 * kernel crashes. */
void fault_init(void);

/* The instruction that a signal interrupted, from what its handler got. 0: unknown. */
uintptr_t interrupted_instruction(const void *context);

/* Where this thread handles faults, since its own stack may be what ran out. NULL: nowhere. */
#define FAULT_STACK_SIZE (64 * 1024)
void fault_stack_set(void *stack, size_t size);

/* What a program can't use at the top of its stack (code.c). */
#define PROGRAM_STACK_GAP (16 * 1024)

/* Call it right before each siglongjmp (tsan.c). Does something only under ThreadSanitizer. Works
 * in a signal's handler. */
void before_siglongjmp(void);

/* What code.c keeps for each thread. in_program is true only while the program's own
 * instructions run: only then may a signal's handler jump to way_out. */
typedef struct {
    sigjmp_buf way_out;
    atomic_bool in_program;
    atomic_bool stopping; /* changed with the thread's mutex held */
    atomic_bool pausing;  /* the same; from code_pause to code_resume */
    atomic_bool paused;   /* the thread waits in park, or for ever in on_freeze */
    atomic_uintptr_t place; /* the address where it is, in the program or a library, or 0: unknown. Old while
                             * the program's instructions run */
    void (*_Atomic interrupt)(void); /* what code_interrupt runs, or NULL. Changed with the mutex held */
    atomic_bool asked;       /* to run it, and it hasn't begun; set with the mutex held */
    atomic_bool interrupted; /* it is running, or the program left it by longjmp */
    bool running;         /* inside code_run; needs the mutex */
    Code *code;           /* becomes NULL with the mutex held */
    GateHandler *handler;
    void *context;
    uintptr_t stack_start, stack_end; /* the program's part of the stack */
    Fault fault;
} ProgramState;

struct Thread {
    void (*run)(void *);
    void *arg;
    char name[16]; /* Linux's limit */
    atomic_int priority;
    size_t stack;  /* what was asked for */
    pthread_t id;  /* set by the thread itself */
    _Atomic(Thread *) next; /* in the list of threads */
    atomic_bool started;    /* id and the next two are set */
    uintptr_t stack_start, stack_end; /* the real stack */
    pthread_mutex_t mutex;
    pthread_cond_t wake;
    bool woken;
    ProgramState program;
    Code *further_of; /* from code_thread_create until its code_run is over. Otherwise NULL */
    char fault_stack[FAULT_STACK_SIZE];
};

/* thread_create, for a further thread of this program, or of none if NULL. */
Thread *thread_create_for(Code *code, const char *name, void (*run)(void *), void *arg, size_t stack,
                          int priority);

/* Makes code_stop, code_pause and code_interrupt work. */
void code_init(void);

/* The signal that takes a thread out of its program, or pauses it there. Linux itself hardly uses it, and gdb lets
 * it pass without stopping. */
#define STOP_SIGNAL SIGURG

/* The signal that runs the program's function in the middle of its instructions (code_interrupt). gdb stops at it,
 * unless told not to (doc/internals/emulator.md). */
#define INTERRUPT_SIGNAL (SIGRTMIN + 1)

/* For a signal's handler: if this thread was running a program, ends it as crashed and doesn't
 * return. */
void code_fault(const Fault *fault);

/* For a signal's handler, with what it got: notes where the program of this thread is, whose instructions
 * the signal interrupted. */
void code_note_place(ProgramState *p, const void *context);

/* True from the start of threads_freeze: no lock may be taken any more. */
bool threads_frozen(void);

/* Puts the terminal back as console_read found it, for good. Before the program ends in any way
 * but exit. Works in a signal's handler. */
void console_restore(void);

/* After a kernel crash: is somebody at a terminal or at the link, who could use kshell? */
bool console_has_user(void);

/* The end after a kernel crash: with an error, and gdb stops here. */
_Noreturn void end_crashed(void);

/* The drivers, for the list in drivers.c. */
extern GraphicsDriver graphics_driver;
extern KeyboardDriver keyboard_driver;
extern MouseDriver mouse_driver;
extern RtcDriver rtc_driver;
extern NvramDriver nvram_driver;
extern SoundDriver sound_driver;
extern DiskDriver disk_driver; /* "sd" in the log */
extern NetworkDriver network_driver;
extern WifiDriver wifi_driver;
extern BluetoothDriver bt_driver;

/* Before anything else of the screen. */
void graphics_init(void);

/* As a screen whose framebuffer the CPU can't reach, such as a separate video card: from the
 * next graphics_set_mode on, no mode says `framebuffer`, no address is given and the crash call
 * answers ERROR_NOT_SUPPORTED. The picture is still shown and in screenshots. */
void graphics_hide_framebuffer(bool hidden);

/* What the screen shows now: three bytes per pixel (red, green, blue), without gaps. Free rgb
 * with free(). False if no mode has been set, or without memory. */
typedef struct {
    unsigned width, height;
    uint8_t *rgb;
} Snapshot;
bool screen_snapshot(Snapshot *out);

/* The same for the screen that crash_open_text started, without locks. False before it. */
bool screen_crash_snapshot(Snapshot *out);

/* Saves screenshot.png in the emulator's folder, or screenshot.error, with the reason.
 * Each one replaces both. */
void screenshot_save(void);

/* ---- The keyboard and the mouse (input.c). What happens while their driver is stopped is
 * lost, and so is a change that changes nothing, such as releasing a key that isn't held. ---- */

/* Before anything else of them. */
void input_init(void);

/* Before the drivers start: this computer has none of its own. */
void input_leave_out_keyboard(void);

/* key is USB's number for it; others are ignored. */
void input_key(unsigned key, bool pressed);
void input_mouse_button(unsigned button, bool pressed); /* 1 left, 2 right, 3 middle */
void input_mouse_move(int x, int y);
void input_mouse_wheel(int steps);
void input_release_all(void);

/* The PC keyboard's lights that are on. */
unsigned input_lights(void);

/* The Bluetooth keyboards and mouse. Also while their drivers are stopped: they appear when
 * those start again. */
void input_connect_paired_keyboard(bool connected);
void input_connect_paired_mouse(bool connected);
/* A second Bluetooth keyboard, on which nothing types. */
void input_connect_simple_keyboard(bool connected);
/* Lost while it isn't connected. */
void input_paired_key(unsigned key, bool pressed);
void input_paired_mouse_move(int x, int y);

/* ---- The invented Bluetooth (bt.c) ---- */

/* Before anything else of it. */
void bt_init(void);

/* A fault: the next pairing that starts ends as one with a wrong number. Once. */
void bt_fail_next_pairing(void);

/* ---- The clock and the NVRAM. Their _init comes before anything else of them ---- */

void rtc_init(void);

/* A fault: as a power cut with an empty battery. */
void rtc_lose_time(void);

void nvram_init(void);

/* ---- Sound (sound.c) and the PC's speakers (speaker.c, or speaker-none.c without SDL3) ---- */

/* Before drivers_start. file: a WAV file for what is played, or NULL. Ends the program with a
 * message if it can't be written. */
void sound_init(const char *file);

/* After window_open. Without it, or if it fails, which is one line in the log, the others do
 * nothing. */
void speaker_init(void);
void speaker_start(void);
void speaker_play(const int16_t *samples, unsigned count);
void speaker_stop(void); /* at once */

/* Starts the program in this file and logs how it ends. After kernel_main, in its thread. */
void start_program_file(const char *path);

/* The file that is the SD card, or NULL for an empty slot. Before drivers_start. Ends the
 * program with a message if it can't be a card; a missing file is only an empty slot. */
void disk_init(const char *path);

/* The SD card as a folder: for fs_add_tree. NULL, and the reason, if it can't be used. */
typedef struct FileTree FileTree;
FileTree *card_folder_open(const char *path, const char **reason);

/* The image of /rom, or NULL for rom.img beside the running program, which may be missing. Before
 * kernel_main. Ends the program with a message if the file that was named can't be opened. */
void rom_image_open(const char *path);

/* The network (network.c). port_offset is added to the ports 1 to 1023, which Linux keeps for
 * the administrator. Before drivers_start. */
void network_init(unsigned port_offset);

/* The cable, or the invented Wi-Fi's connection. Also while the driver is stopped. With neither
 * connected only 127.x.x.x can be reached (network-interfaces.c). */
typedef enum { NETWORK_ETHERNET, NETWORK_WIFI, NETWORK_INTERFACES } NetworkInterfaceNumber;
void network_set_connected(NetworkInterfaceNumber, bool connected);

/* ---- The invented Wi-Fi (wifi.c) ---- */

/* Before anything else of it. */
void wifi_init(void);

/* A fault: the joined network is lost. Harmless when none is joined. */
void wifi_drop(void);

/* ---- The window (window.c, or window-none.c without SDL3) ---- */

/* The first thread calls these three. window_open ends the program with a message if it can't.
 * signals: those that main.c blocked; window_run answers them. It returns when the window is
 * closed or a signal asks to stop. */
void window_open(const sigset_t *signals);
void window_run(void);
void window_close(void);
bool window_is_open(void); /* any thread, also after a crash */

/* The environment variable that tells a restarted emulator where its window was, and its text
 * now, with the name. False without a window. */
#define WINDOW_PLACE "TWO_OF_HEARTS_WINDOW"
bool window_place(char *text, size_t size);

/* After a kernel crash. The first one freezes the threads, and leaves the last picture on the
 * window; the second waits until it is closed. Both do nothing without a window. */
void window_crashed(void);
void window_wait_closed(void);

/* While kshell runs after a crash of the window's own thread: call it often, in that thread, to
 * keep the window working. In others it does nothing. */
void window_work_crashed(void);

#endif

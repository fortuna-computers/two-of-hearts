/* posix.1: sockets, for its own code. Full description: doc/internals/posix.md, "Sockets" */
#ifndef POSIX_SOCKETS_H
#define POSIX_SOCKETS_H

#include <netinet/in.h>
#include <stdbool.h>
#include <stdint.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/un.h>

#include "network-entry.h"
#include "posix.h"
#include "threads.h"

/* ---- Options: socket-options.c ---- */

/* Those that are only kept and given back. */
enum { KEPT_OPTIONS = 8 };

typedef struct {
    bool keepalive, no_delay; /* the kernel's: in `settings` too, while there is a connection */
    int least;                /* to receive at once: SO_RCVLOWAT */
    struct timeval receive_limit, send_limit; /* 0: none */
    struct linger linger;
    int kept[KEPT_OPTIONS];
} SocketOptions;

extern const SocketOptions socket_options_at_first;

/* ---- Local sockets: socket-local.c ---- */

#define LOCAL_PATH_SIZE (sizeof((struct sockaddr_un *)0)->sun_path + 1) /* as the program gives it, with a zero */
#define LOCAL_NAME_SIZE 96 /* "/proc/2147483647/shared/socket-connection-4294967295-ffffffff.beside-to-server" */

/* What the stream at a path is for, by its name. */
typedef enum {
    LOCAL_NONE, /* not one of these */
    LOCAL_SERVER,
    LOCAL_MESSAGES,
    LOCAL_CONNECTION,
} LocalKind;

/* What only these have. Each stream can be NULL. */
typedef struct {
    Stream *writer; /* of a connection: to the other side. Else what keeps its own streams from looking ended */
    Stream *sent, *received; /* of a connection: for what goes beside the bytes */
    Stream *other; /* until the connection is accepted: it ends with the server. Of messages: where they go */
    int program;   /* on the other side. 0: not known */
    bool is_handed_over; /* to a child, so its names stay when this program closes it */
    char name[LOCAL_NAME_SIZE]; /* of a server's stream or of its own for messages; or of a connection that waits to be
                                 * accepted, without the endings. "": none */
    char here[LOCAL_PATH_SIZE], there[LOCAL_PATH_SIZE]; /* "": none, or not known */
    char sender[LOCAL_PATH_SIZE];                       /* of the message that was read already */
} LocalSide;

/* ---- Messages of UDP: socket-udp.c ---- */

enum { ANSWERS_MOST = 4 };

/* A stream that sends from the socket's port to one address. */
typedef struct {
    Stream *stream; /* NULL: none */
    struct sockaddr_in to;
} Answer;

typedef struct {
    Answer answers[ANSWERS_MOST]; /* the last used first */
    Stream *full;                 /* of these, the one that had no room the last time. NULL: none */
    bool has_message;             /* read already, by MSG_PEEK or poll */
    char *message;
    size_t size;
    struct sockaddr_in sender;
} Messages;

/* What a receive tells beside the bytes. Of a connection nothing. */
typedef struct {
    bool has_sender;
    bool is_local; /* which of the two */
    struct sockaddr_in sender;
    char local_sender[LOCAL_PATH_SIZE];
    int flags; /* MSG_TRUNC */
} Beside;

/* ---- The record: socket.c ---- */

typedef enum {
    SOCKET_NEW, /* also after a connection that failed */
    SOCKET_BOUND, /* of UDP, also one that got a port by itself */
    SOCKET_LISTENING,
    SOCKET_CONNECTING,
    SOCKET_CONNECTED, /* also when it is over. Of UDP: it has an address to send to */
} SocketState;

typedef struct {
    DescriptorRecord record; /* first. Its stream is a server's since SOCKET_BOUND, and then a connection's */
    volatile int lock[1];    /* of what follows, and of changing the stream. Never held in a call that waits */
    int type;                /* SOCK_STREAM or SOCK_DGRAM */
    SocketState state;
    bool closed;
    bool chose_port;         /* of UDP: by bind, so that it stays when connect is undone */
    bool connect_unfinished; /* a connect has returned before the end, so another one is to tell how it went */
    bool receiving_ended, sending_ended; /* by shutdown */
    bool error_told;                     /* of a connection that is over, which is done once */
    int error;                           /* of errno: why it couldn't connect, until somebody is told */
    int receivers;                       /* threads that wait to receive */
    char folder[NETWORK_PATH_SIZE];      /* of the stream's entry */
    struct sockaddr_in here;             /* port 0: not known, and not bound */
    struct sockaddr_in there;
    char *ahead; /* what MSG_PEEK has read; NULL: nothing */
    size_t ahead_from, ahead_end;
    SocketOptions options;
    Messages messages; /* only of SOCK_DGRAM */
    LocalSide *local;  /* NULL: of the network, and then `folder`, `here` and `there` count */
} Socket;

/* A new one, without a stream. NULL, and errno. */
Socket *socket_make(int type);

/* Gives it a number. After an error it is gone. */
int socket_give_number(Socket *socket, int flags);

/* To be given back by socket_release. flags: as descriptor_hold. NULL, and errno: ENOTSOCK. */
Socket *socket_hold(int number, int *flags);
void socket_release(Socket *socket);

Stream *socket_stream(const Socket *socket);

/* The one to send by: another only in a local connection. */
Stream *socket_writer(Socket *socket);

/* These two with the lock. Closes the one that it has. */
void socket_drop_stream(Socket *socket);

/* After an error of the kernel it has none. how: OPEN_READ for a server. */
Error socket_create_entry(Socket *socket, const NetworkEntry *wanted, unsigned how);

/* The hook of descriptors.h. */
bool socket_of_stream(int number, Stream *stream, DescriptorRecord **record);

/* Whether fstat says that it is one. */
bool is_socket_path(const char *path);

/* ---- Waiting: socket.c ---- */

typedef struct {
    bool tries_once, has_end;
    Until until;
} SocketLimit;

/* limit: one of the options. */
SocketLimit socket_limit(bool tries_once, const struct timeval *limit);

/* In ms, for a call of the kernel. */
uint32_t socket_limit_left(const SocketLimit *limit);

/* Whether the call goes on after this error, which an interruption gave. */
bool socket_goes_on(Error e, const SocketLimit *limit);

/* Until the stream may have something, or room, or for no reason: then the caller tries again. */
Error socket_wait(Socket *socket, Stream *stream, WaitFor wanted, const SocketLimit *limit);

/* ---- TCP: socket-tcp.c ---- */

/* The kernel's server at this address, which `here` then has, with the real port. Of UDP too. 0, or -1 and errno. With
 * the lock. */
int socket_start_server(Socket *socket, const struct sockaddr_in *here);

/* The address to send to: 0.0.0.0 is this computer, as in Linux. */
struct sockaddr_in socket_destination(const struct sockaddr_in *given);

/* Learns whether it is connected by now. If it failed it is SOCKET_NEW, and has its `error`. With the lock. */
void socket_look(Socket *socket);

/* The same, and then the error, or 0: the caller tells it. */
int socket_take_error(Socket *socket);

/* ---- Messages: socket-udp.c ---- */

/* Gives it a port if it has none, or a local one its stream. 0, or -1 and errno. With the lock. */
int udp_begin(Socket *socket);

/* address NULL: that of connect. */
ssize_t udp_send(Socket *socket, const void *from, size_t size, int flags, bool tries_once,
                 const struct sockaddr *address, socklen_t address_size);
ssize_t udp_receive(Socket *socket, void *to, size_t size, int flags, bool tries_once, Beside *beside);

int udp_connect(Socket *socket, const struct sockaddr_in *there);
void udp_disconnect(Socket *socket);

/* Whether a message waits that is for this socket. Those of others, after connect, are thrown away. */
bool udp_has_message(Socket *socket);

/* These two with the lock. */
void udp_close_answers(Socket *socket);
void udp_forget_message(Socket *socket);

/* ---- Local: socket-local.c ---- */

LocalKind local_kind(const char *path);

/* Takes away the name that the link of one leads to. Who has it open goes on. */
void local_remove(const char *target);

/* Gives a new socket its LocalSide. false, and errno. */
bool local_make(Socket *socket);

int local_bind(Socket *socket, const struct sockaddr *address, socklen_t size);
int local_connect(Socket *socket, const struct sockaddr *address, socklen_t size, bool tries_once);

/* The next visitor of a server. ERROR_FILE_NOT_FOUND: it is gone already. ERROR_TIME_LIMIT: none waits. */
Error local_visitor(Stream *server, Socket **visitor);

/* With the lock: before the socket's stream is closed, its others and its names. */
void local_drop(Socket *socket);

/* Whether the connection wasn't accepted yet, so that a wait must also look at the server. Looks first. */
bool local_waits_for_accept(Socket *socket);

/* The same with the lock, and closes the connection if the server is gone. The stream that ends with the server; NULL:
 * it was accepted. */
Stream *local_look(Socket *socket);

/* Gives it its own stream for messages. 0, or -1 and errno. With the lock. */
int local_begin_messages(Socket *socket);

ssize_t local_send_message(Socket *socket, const void *from, size_t size, bool tries_once, const struct sockaddr *address,
                           socklen_t address_size);

/* Takes the sender's path, which goes before the bytes, out of a message that was read. With the lock. */
void local_split_message(Socket *socket, char *message, size_t *size);

/* To a program, cut if there is less room. 0, or -1 and errno. */
int local_give_address(const char *path, struct sockaddr *to, socklen_t *size);

/* A program gets one stream for each label, and a local socket needs more: those after the first have these after the
 * label of the number. */
enum { LOCAL_MORE = 4 };
extern const char *const local_labels[LOCAL_MORE]; /* the longest is ".received" */

/* All of this number, for a new program: first its main one. NULL for what it hasn't. false: it is no local socket. */
bool local_hand_over(int number, Stream *all[1 + LOCAL_MORE]);

/* From the parent, as this number. false: no memory. *socket NULL: it isn't one. */
bool local_take_over(int number, Stream *stream, const char *path, Socket **socket);

/* ---- Addresses: socket-address.c ---- */

/* As the kernel writes them, "10.0.0.5:80", and back. */
void address_to_text(const struct sockaddr_in *address, char text[NETWORK_ADDRESS_SIZE]);
bool address_from_text(const char *text, struct sockaddr_in *address);

/* What a program gives. 0, or -1 and errno. */
int address_take(const struct sockaddr *from, socklen_t size, struct sockaddr_in *address);

/* To a program, cut if there is less room. 0, or -1 and errno. */
int address_give(const struct sockaddr_in *address, struct sockaddr *to, socklen_t *size);

/* ---- Settings ---- */

/* `settings` of an entry. */
Error socket_open_settings(const char *folder, unsigned how, Database **settings);

/* This side's address, as the kernel has it. false: not known. With the lock. */
bool socket_read_here(Socket *socket);

/* Tells the kernel the options of a new connection, if they aren't the usual ones. With the lock. */
void socket_send_options(Socket *socket);

/* One of the three that can be changed. With the lock. */
Error socket_change(const Socket *socket, const char *key, bool value);

/* ---- Moving bytes: socket-move.c ---- */

/* Whether a receive needs no wait, whatever the kernel says. */
bool socket_has_ahead(Socket *socket);

ssize_t socket_read(DescriptorRecord *record, int flags, void *to, size_t size);
ssize_t socket_write(DescriptorRecord *record, int flags, const void *from, size_t size);

#endif

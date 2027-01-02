/* posix.1: sockets, for its own code. Full description: doc/internals/posix.md, "Sockets" */
#ifndef POSIX_SOCKETS_H
#define POSIX_SOCKETS_H

#include <netinet/in.h>
#include <stdbool.h>
#include <stdint.h>
#include <sys/socket.h>
#include <sys/time.h>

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
    struct sockaddr_in sender;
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
    Messages messages; /* only of UDP */
} Socket;

/* A new one, without a stream. NULL, and errno. */
Socket *socket_make(int type);

/* Gives it a number. After an error it is gone. */
int socket_give_number(Socket *socket, int flags);

/* To be given back by socket_release. flags: as descriptor_hold. NULL, and errno: ENOTSOCK. */
Socket *socket_hold(int number, int *flags);
void socket_release(Socket *socket);

Stream *socket_stream(const Socket *socket);

/* These two with the lock. Closes the one that it has. */
void socket_drop_stream(Socket *socket);

/* After an error of the kernel it has none. how: OPEN_READ for a server. */
Error socket_create_entry(Socket *socket, const NetworkEntry *wanted, unsigned how);

/* The hook of descriptors.h. */
bool socket_of_stream(Stream *stream, DescriptorRecord **record);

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

/* ---- UDP: socket-udp.c ---- */

/* Gives it a port if it has none. 0, or -1 and errno. With the lock. */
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

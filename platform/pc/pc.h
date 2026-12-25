/* Shared by the files of platform/pc only. */
#ifndef PC_H
#define PC_H

/* Before any other call: keeps what a restart needs and the start time. */
void system_init(char **argv);

/* A kernel crash if this thread holds an irq_lock. */
void check_no_irq_lock(const char *call);

#endif

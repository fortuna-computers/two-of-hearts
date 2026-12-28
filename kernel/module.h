/* How a module announces itself, so that nothing else has to name it.
 * Full description: doc/internals/resolver.md */
#ifndef MODULE_H
#define MODULE_H

typedef void ModuleInit(void);

/* In the module's own file: MODULE(thermometer_init);. The kernel calls it once, before the
 * drivers start, in no order: it may only register, and use no other module. */
#define MODULE(init)                                                                     \
    static ModuleInit *const init##_module __attribute__((used, section("kernel_modules"))) = \
        init

/* Calls them all. After resolver_init. */
void modules_init(void);

#endif

/* Isolate the SDK hook from the real pthread runtime and crt0. */
#ifdef __cplusplus
extern "C" {
#endif
void __libpthreadglue_init(void);

int pthread_init(void)
{
    return INIT_RESULT;
}

void _start(void)
{
    __libpthreadglue_init();
    for (;;) {}
}
#ifdef __cplusplus
}
#endif

/* Minimal EE startup using native APIs instead of the newlib runtime. */
#include <sio.h>
#include <unistd.h>

#ifdef __cplusplus
extern "C" {
#endif
void _libcglue_init(void) {}
void _libcglue_deinit(void) {}
void _libcglue_args_parse(int argc, char **argv)
{
    (void)argc;
    (void)argv;
}
#ifdef __cplusplus
}
#endif

int main(void)
{
    sio_putsn("Minimal EE startup without newlib initialization\n");
#ifdef IMMEDIATE_EXIT
    _exit(0);
#endif
    return 0;
}

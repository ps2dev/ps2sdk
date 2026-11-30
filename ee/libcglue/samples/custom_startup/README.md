# Minimal and custom EE startup

The runnable sample uses the standard EE crt0 with custom no-op libcglue
hooks. It writes a message to the EE serial console and returns without
initializing newlib or pthreads. Build it with `make` (or `make -f
Makefile.sample` in the source tree). Use `NEWLIB_NANO=1` for the nano variant.

The build also runs link regression checks (`make check`) for custom startup
without crt0, with and without default libraries and with a custom `_exit`.
The standalone pthread initialization hook is tested with both success and
failure stubs in C and C++ (with and without exceptions). The normal and
minimal EE ELF paths are checked with full and nano newlib. The minimal path
must not link the allocator, pthread initialization or exit dispatcher.

`pthread.c`, `custom_exit.c` and `normal.c` are link probes; in particular,
the standalone startup probes have no stack or kernel initialization and
must not be run on hardware. Custom runtimes that need to detect pthread
initialization failure without a termination hook can call `pthread_init()`
directly.

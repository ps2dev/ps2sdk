/* A custom runtime may provide its own termination hook. */
void _exit(int status)
{
    (void)status;
    for (;;) {}
}

#include <stdlib.h>

static void cleanup(void) {}

int main(void)
{
    if (atexit(cleanup) != 0)
        return 1;
    exit(0);
}

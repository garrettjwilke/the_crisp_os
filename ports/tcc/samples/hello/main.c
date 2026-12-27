/*
 * hello — minimal CLI app for TinyCC on the crisp OS
 */
#include <stdio.h>

int main(int argc, char **argv)
{
    printf("Hello from TinyCC on the crisp OS!\n");
    printf("argc = %d, argv[0] = %s\n", argc, argc > 0 ? argv[0] : "(none)");
    return 0;
}

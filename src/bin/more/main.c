/* /bin/more — simple screen-at-a-time text pager */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <termios.h>
#include <sys/ioctl.h>

static int read_key(void)
{
    struct termios oldt, rawt;
    int have = (tcgetattr(STDIN_FILENO, &oldt) == 0);
    if (have) {
        rawt = oldt;
        cfmakeraw(&rawt);
        tcsetattr(STDIN_FILENO, TCSANOW, &rawt);
    }
    int c = getchar();
    if (have)
        tcsetattr(STDIN_FILENO, TCSANOW, &oldt);
    return c;
}

static int page_fp(FILE *fp, int rows)
{
    char buf[512];
    int shown = 0;
    while (fgets(buf, sizeof(buf), fp)) {
        fputs(buf, stdout);
        shown++;
        if (shown >= rows - 1) {
            fputs("--More--", stdout);
            fflush(stdout);
            int c = read_key();
            fputs("\r        \r", stdout);
            fflush(stdout);
            if (c == 'q' || c == 'Q' || c == 0x03 || c == EOF)
                return 1;
            if (c == '\r' || c == '\n')
                shown = rows - 2;
            else
                shown = 0;
        }
    }
    return 0;
}

int main(int argc, char **argv)
{
    int rows = 22;
    struct winsize ws;
    if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == 0 && ws.ws_row > 4)
        rows = (int)ws.ws_row;

    if (argc < 2) {
        page_fp(stdin, rows);
        return 0;
    }
    for (int i = 1; i < argc; i++) {
        FILE *fp = fopen(argv[i], "r");
        if (!fp) { printf("more: cannot open %s\n", argv[i]); continue; }
        int quit = page_fp(fp, rows);
        fclose(fp);
        if (quit) break;
    }
    return 0;
}

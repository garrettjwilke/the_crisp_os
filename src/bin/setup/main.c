/*
 * /bin/setup — the crisp OS first-time home directory & user setup CLI
 *
 * Stores the username and XDG home layout exclusively on the mounted
 * /home disk (HD20_the_crisp_home.hda) so OS images can be rebuilt cleanly
 * without losing user files or configs.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <ctype.h>
#include <crisp_tty.h>
#include <crisp_xdg.h>

#define USER_MAX 20

static int username_filter(int c)
{
    if (c == ' ')
        return '_';
    if (c >= 'A' && c <= 'Z')
        return c - 'A' + 'a';
    if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_')
        return c;
    return 0;
}

int main(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    struct stat st;
    if (stat("/home", &st) != 0 || !S_ISDIR(st.st_mode)) {
        puts("setup: /home is not available.");
        return 1;
    }

    fputs("\x1b[2J\x1b[H\x1b[?25h", stdout);
    puts("the crisp setup\n");
    puts("please enter your preferred username");
    puts("(lowercase, numbers, dashes, and underscores only)\n");

    char user[USER_MAX + 1];
    do {
        crisp_readline("username: ", user, sizeof(user), username_filter);
    } while (user[0] == '\0');

    char home_dir[512];
    snprintf(home_dir, sizeof(home_dir), "/home/%s", user);
    if (crisp_setup_create_home(user, 0) != 0) {
        puts("setup: could not create home directory.");
        return 1;
    }

    printf("\nCreated home directory: %s\n", home_dir);
    puts("Setup complete! Starting the crisp shell...\n");
    return 0;
}

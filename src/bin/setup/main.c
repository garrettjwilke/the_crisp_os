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

#define USER_MAX 20

static void write_text_file(const char *path, const char *content)
{
    FILE *fp = fopen(path, "w");
    if (!fp)
        return;
    fputs(content, fp);
    fclose(fp);
}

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
    char p[512];
    snprintf(home_dir, sizeof(home_dir), "/home/%s", user);

    /* Create user home & XDG directory layout */
    mkdir(home_dir, 0755);

    snprintf(p, sizeof(p), "%s/.config", home_dir);
    mkdir(p, 0755);

    snprintf(p, sizeof(p), "%s/.local", home_dir);
    mkdir(p, 0755);

    snprintf(p, sizeof(p), "%s/.local/bin", home_dir);
    mkdir(p, 0755);

    snprintf(p, sizeof(p), "%s/.local/share", home_dir);
    mkdir(p, 0755);

    snprintf(p, sizeof(p), "%s/.cache", home_dir);
    mkdir(p, 0755);

    snprintf(p, sizeof(p), "%s/Documents", home_dir);
    mkdir(p, 0755);

    snprintf(p, sizeof(p), "%s/Downloads", home_dir);
    mkdir(p, 0755);

    /* Save username exclusively on the home disk */
    char uline[32];
    snprintf(uline, sizeof(uline), "%s\n", user);
    write_text_file("/home/.crisp_user", uline);

    /* Create starter XDG dotfiles */
    snprintf(p, sizeof(p), "%s/.profile", home_dir);
    write_text_file(p,
        "# the crisp OS user profile (sourced on login)\n"
        "# Uncomment to start in light mode:\n"
        "# theme\n");

    snprintf(p, sizeof(p), "%s/.bashrc", home_dir);
    write_text_file(p,
        "# the crisp OS shell config (~/.bashrc)\n"
        "# Prompt escapes: \\u = username, \\w = directory, \\h = hostname\n"
        "PS1='\\u:\\w$ '\n"
        "\n"
        "# Cursor style: underline (default) or block\n"
        "CURSOR=underline\n"
        "# CURSOR=block\n"
        "\n"
        "# Uncomment for light mode on startup:\n"
        "# theme\n");

    snprintf(p, sizeof(p), "%s/.config/mimeapps.list", home_dir);
    write_text_file(p,
        "# the crisp OS user MIME associations\n"
        "[Default Applications]\n"
        "text/plain=/bin/editor\n"
        "text/x-shellscript=/bin/sh\n");

    snprintf(p, sizeof(p), "%s/Documents/welcome.txt", home_dir);
    write_text_file(p,
        "Welcome to your home directory on the crisp OS!\n"
        "\n"
        "This disk (HD20_the_crisp_home.hda) is separate from the OS,\n"
        "so you can rebuild the OS anytime without losing your files.\n"
        "\n"
        "XDG folders created for you:\n"
        "  ~/.config/      app & desktop configs (mimeapps.list)\n"
        "  ~/.local/bin/   your own commands (automatically in PATH)\n"
        "  ~/.local/share/ app data\n"
        "  ~/.cache/       cache files\n"
        "  ~/.profile      login script\n");

    printf("\nCreated home directory: %s\n", home_dir);
    puts("Setup complete! Starting the crisp shell...\n");
    return 0;
}

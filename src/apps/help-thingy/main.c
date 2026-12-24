/*
 * /bin/help-thingy — the crisp OS friendly command help viewer
 *
 * Reads plain-text Markdown help pages from /etc/help/<cmd>.md.
 * Every CLI app in src/apps/<name>/ provides its own help.md alongside main.c.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <dirent.h>
#include <sys/ioctl.h>

static int g_rows = 24;
static int g_cols = 64;

static int wait_page(int *line_count)
{
    if (*line_count < g_rows - 2)
        return 0;
    fputs("\x1b[7m -- more (Space/Enter) or q to quit -- \x1b[0m", stdout);
    int c = getchar();
    fputs("\r\x1b[K", stdout);
    *line_count = 0;
    return (c == 'q' || c == 'Q' || c == 0x03) ? 1 : 0;
}

static void list_commands(void)
{
    DIR *d = opendir("/etc/help");
    if (!d) {
        puts("help-thingy: /etc/help not found");
        return;
    }

    char names[64][28];
    int count = 0;
    struct dirent *ent;
    while ((ent = readdir(d)) != NULL && count < 64) {
        size_t n = strlen(ent->d_name);
        if (n > 3 && strcmp(ent->d_name + n - 3, ".md") == 0) {
            size_t base = n - 3;
            if (base >= sizeof(names[0])) base = sizeof(names[0]) - 1;
            memcpy(names[count], ent->d_name, base);
            names[count][base] = '\0';
            count++;
        }
    }
    closedir(d);

    /* Simple bubble sort alphabetically */
    for (int i = 0; i < count; i++) {
        for (int j = i + 1; j < count; j++) {
            if (strcmp(names[i], names[j]) > 0) {
                char tmp[28];
                strcpy(tmp, names[i]);
                strcpy(names[i], names[j]);
                strcpy(names[j], tmp);
            }
        }
    }

    fputs("\x1b[7m the crisp help-thingy ", stdout);
    for (int i = 23; i < g_cols; i++) putchar(' ');
    fputs("\x1b[0m\n\n", stdout);

    puts("Available commands (type 'help <command>' for examples):\n");

    int col_w = 15;
    int per_row = g_cols / col_w;
    if (per_row < 1) per_row = 1;

    for (int i = 0; i < count; i++) {
        printf("  %-13s", names[i]);
        if ((i + 1) % per_row == 0 || i + 1 == count)
            putchar('\n');
    }

    puts("\nShell tips: | (pipe)  > / >> / < (redirect)  Tab (complete)");
    puts("            Up/Down (history)  KEY=VAL (env)  ~ (home)");
}

static int show_page(const char *cmd)
{
    char path[96];
    snprintf(path, sizeof(path), "/etc/help/%s.md", cmd);
    FILE *fp = fopen(path, "r");
    if (!fp) {
        printf("help-thingy: no help page for '%s'\n", cmd);
        puts("Run 'help' with no arguments to see all documented commands.");
        return 1;
    }

    char line[160];
    int shown = 0;

    while (fgets(line, sizeof(line), fp)) {
        size_t n = strlen(line);
        while (n > 0 && (line[n - 1] == '\n' || line[n - 1] == '\r'))
            line[--n] = '\0';

        if (line[0] == '#' && line[1] == ' ') {
            fputs("\x1b[7m ", stdout);
            fputs(line + 2, stdout);
            int pad = g_cols - (int)strlen(line + 2) - 1;
            for (int i = 0; i < pad; i++) putchar(' ');
            fputs("\x1b[0m\n", stdout);
            shown++;
        } else if (line[0] == '>' && line[1] == ' ') {
            printf("%s\n", line + 2);
            shown++;
        } else if (line[0] == '-' && line[1] == ' ') {
            printf("\n* %s\n", line + 2);
            shown += 2;
        } else if (line[0] == '`' && n >= 2 && line[n - 1] == '`') {
            line[n - 1] = '\0';
            printf("    %s\n", line + 1);
            shown++;
        } else if (line[0] == '\0') {
            /* skip extra blank lines; spacing handled by '-' headers */
        } else {
            printf("%s\n", line);
            shown++;
        }

        if (wait_page(&shown))
            break;
    }

    putchar('\n');
    fclose(fp);
    return 0;
}

int main(int argc, char **argv)
{
    struct winsize ws;
    if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == 0 && ws.ws_row > 4 && ws.ws_col > 20) {
        g_rows = ws.ws_row;
        g_cols = ws.ws_col;
    }

    if (argc < 2 || strcmp(argv[1], "--list") == 0 || strcmp(argv[1], "-l") == 0) {
        list_commands();
        return 0;
    }
    return show_page(argv[1]);
}

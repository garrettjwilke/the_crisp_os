/*
 * /bin/crisp-help — the crisp OS friendly command help viewer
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

static void scan_help_dir(const char *dir_path, char names[][256], int *count, int max_n)
{
    DIR *d = opendir(dir_path);
    struct dirent *ent;
    if (!d)
        return;
    while ((ent = readdir(d)) != NULL && *count < max_n) {
        size_t n = strlen(ent->d_name);
        if (n > 3 && strcmp(ent->d_name + n - 3, ".md") == 0) {
            size_t base = n - 3;
            char cand[256];
            int dup = 0;
            if (base >= sizeof(cand)) base = sizeof(cand) - 1;
            memcpy(cand, ent->d_name, base);
            cand[base] = '\0';
            for (int i = 0; i < *count; i++) {
                if (strcmp(names[i], cand) == 0) {
                    dup = 1;
                    break;
                }
            }
            if (!dup) {
                strcpy(names[*count], cand);
                (*count)++;
            }
        }
    }
    closedir(d);
}

static void list_commands(void)
{
    char names[96][256];
    int count = 0;

    scan_help_dir("/etc/help", names, &count, 96);
    scan_help_dir("/apps/etc/help", names, &count, 96);
    if (count == 0) {
        puts("crisp-help: /etc/help not found");
        return;
    }

    /* Simple bubble sort alphabetically */
    for (int i = 0; i < count; i++) {
        for (int j = i + 1; j < count; j++) {
            if (strcmp(names[i], names[j]) > 0) {
                char tmp[256];
                strcpy(tmp, names[i]);
                strcpy(names[i], names[j]);
                strcpy(names[j], tmp);
            }
        }
    }

    fputs("\x1b[7m the crisp help ", stdout);
    for (int i = 16; i < g_cols; i++) putchar(' ');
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
    char path[512];
    FILE *fp;
    snprintf(path, sizeof(path), "/etc/help/%s.md", cmd);
    fp = fopen(path, "r");
    if (!fp) {
        snprintf(path, sizeof(path), "/apps/etc/help/%s.md", cmd);
        fp = fopen(path, "r");
    }
    if (!fp) {
        printf("crisp-help: no help page for '%s'\n", cmd);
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

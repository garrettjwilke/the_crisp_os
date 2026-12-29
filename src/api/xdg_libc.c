/*
 * the crisp OS — XDG paths, MIME registry, and crisp_open_file
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>
#include "crisp_xdg.h"
#include "crisp_config.h"
#include "crisp_gui.h"

static int copy_env_or(const char *env, const char *fallback, char *out, size_t cap)
{
    const char *v = getenv(env);
    if (!out || cap == 0)
        return -1;
    if (v && v[0])
        snprintf(out, cap, "%s", v);
    else
        snprintf(out, cap, "%s", fallback);
    return 0;
}

int crisp_xdg_home(char *out, size_t cap)
{
    return copy_env_or("HOME", "/home", out, cap);
}

int crisp_xdg_config(char *out, size_t cap)
{
    char home[512];
    const char *v = getenv("XDG_CONFIG_HOME");
    if (!out || cap == 0)
        return -1;
    if (v && v[0]) {
        snprintf(out, cap, "%s", v);
        return 0;
    }
    crisp_xdg_home(home, sizeof(home));
    snprintf(out, cap, "%s/.config", home);
    return 0;
}

int crisp_xdg_data(char *out, size_t cap)
{
    char home[512];
    const char *v = getenv("XDG_DATA_HOME");
    if (!out || cap == 0)
        return -1;
    if (v && v[0]) {
        snprintf(out, cap, "%s", v);
        return 0;
    }
    crisp_xdg_home(home, sizeof(home));
    snprintf(out, cap, "%s/.local/share", home);
    return 0;
}

int crisp_xdg_cache(char *out, size_t cap)
{
    char home[512];
    const char *v = getenv("XDG_CACHE_HOME");
    if (!out || cap == 0)
        return -1;
    if (v && v[0]) {
        snprintf(out, cap, "%s", v);
        return 0;
    }
    crisp_xdg_home(home, sizeof(home));
    snprintf(out, cap, "%s/.cache", home);
    return 0;
}

int crisp_xdg_bin(char *out, size_t cap)
{
    char home[512];
    if (!out || cap == 0)
        return -1;
    crisp_xdg_home(home, sizeof(home));
    snprintf(out, cap, "%s/.local/bin", home);
    return 0;
}

int crisp_setup_normalize_username(const char *in, char *out, size_t cap)
{
    int n = 0;
    if (!in || !out || cap < 2)
        return -1;
    while (*in && n < 20 && (size_t)n + 1 < cap) {
        char c = *in++;
        if (c == ' ')
            c = '_';
        if (c >= 'A' && c <= 'Z')
            c = (char)(c - 'A' + 'a');
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
            c == '-' || c == '_')
            out[n++] = c;
    }
    out[n] = '\0';
    return n > 0 ? n : -1;
}

static void setup_write_file(const char *path, const char *content)
{
    FILE *fp = fopen(path, "w");
    if (!fp)
        return;
    if (content)
        fputs(content, fp);
    fclose(fp);
}

int crisp_setup_create_home(const char *user, int start_desktop)
{
    char home_dir[512];
    char p[512];
    char uline[32];

    if (!user || !user[0])
        return -1;
    snprintf(home_dir, sizeof(home_dir), "/home/%s", user);
    if (mkdir(home_dir, 0755) != 0) {
        struct stat st;
        if (stat(home_dir, &st) != 0 || !S_ISDIR(st.st_mode))
            return -1;
    }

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

    snprintf(uline, sizeof(uline), "%s\n", user);
    setup_write_file("/home/.crisp_user", uline);

    snprintf(p, sizeof(p), "%s/.profile", home_dir);
    setup_write_file(p,
        "# the crisp OS user profile (sourced on login)\n"
        "# Uncomment to start in light mode:\n"
        "# theme\n");

    snprintf(p, sizeof(p), "%s/.bashrc", home_dir);
    setup_write_file(p,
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
    setup_write_file(p,
        "# the crisp OS user MIME associations\n"
        "[Default Applications]\n"
        "text/plain=/bin/editor\n"
        "text/x-shellscript=/bin/sh\n");

    snprintf(p, sizeof(p), "%s/Documents/welcome.txt", home_dir);
    setup_write_file(p,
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

    if (start_desktop) {
        snprintf(p, sizeof(p), "%s/.config/desktop", home_dir);
        mkdir(p, 0755);
        snprintf(p, sizeof(p), "%s/.config/desktop/prefs", home_dir);
        setup_write_file(p, "boot_desktop=1\n");
    }
    return 0;
}

static const char *ext_of(const char *path)
{
    const char *dot = 0;
    const char *p;
    if (!path)
        return "";
    for (p = path; *p; p++) {
        if (*p == '/')
            dot = 0;
        else if (*p == '.')
            dot = p;
    }
    return dot ? dot : "";
}

static int magic_type(const char *path, char *out, size_t cap)
{
    unsigned char buf[8];
    int fd = open(path, O_RDONLY);
    int n;
    if (fd < 0)
        return -1;
    n = (int)read(fd, buf, sizeof(buf));
    close(fd);
    if (n >= 2 && buf[0] == '#' && buf[1] == '!') {
        snprintf(out, cap, "text/x-shellscript");
        return 0;
    }
    if (n >= 4 && buf[0] == 0x7f && buf[1] == 'E' && buf[2] == 'L' && buf[3] == 'F') {
        snprintf(out, cap, "application/x-crisp-exec");
        return 0;
    }
    if (n >= 4 && buf[0] == 'C' && buf[1] == 'R' && buf[2] == 'X' && buf[3] == '1') {
        snprintf(out, cap, "application/x-crisp-exec");
        return 0;
    }
    return -1;
}

int mime_type_for_path(const char *path, char *out, size_t cap)
{
    const char *ext;
    if (!path || !out || cap == 0)
        return -1;
    ext = ext_of(path);
    if (strcasecmp(ext, ".txt") == 0 || strcasecmp(ext, ".md") == 0 ||
        strcasecmp(ext, ".log") == 0 || strcasecmp(ext, ".cfg") == 0 ||
        strcasecmp(ext, ".ini") == 0 || strcasecmp(ext, ".conf") == 0)
        snprintf(out, cap, "text/plain");
    else if (strcasecmp(ext, ".sh") == 0)
        snprintf(out, cap, "text/x-shellscript");
    else if (strcasecmp(ext, ".html") == 0 || strcasecmp(ext, ".htm") == 0)
        snprintf(out, cap, "text/html");
    else if (strcasecmp(ext, ".epub") == 0)
        snprintf(out, cap, "application/epub+zip");
    else if (strcasecmp(ext, ".png") == 0)
        snprintf(out, cap, "image/png");
    else if (strcasecmp(ext, ".bmp") == 0)
        snprintf(out, cap, "image/bmp");
    else if (strcasecmp(ext, ".pntg") == 0)
        snprintf(out, cap, "image/x-macpaint");
    else if (strcasecmp(ext, ".thm") == 0)
        snprintf(out, cap, "application/x-crisp-theme");
    else if (strcasecmp(ext, ".pat") == 0)
        snprintf(out, cap, "application/x-crisp-pattern");
    else if (magic_type(path, out, cap) == 0)
        return 0;
    else
        snprintf(out, cap, "application/octet-stream");
    return 0;
}

static int lookup_assoc(const char *file, const char *mime, char *out, size_t cap)
{
    FILE *fp;
    char line[512];
    size_t mlen;
    if (!file || !mime || !out)
        return -1;
    fp = fopen(file, "r");
    if (!fp)
        return -1;
    mlen = strlen(mime);
    while (fgets(line, sizeof(line), fp)) {
        char *p = line;
        char *eq;
        while (*p == ' ' || *p == '\t')
            p++;
        if (*p == '#' || *p == '[' || *p == '\n' || *p == '\0')
            continue;
        if (strncmp(p, mime, mlen) == 0 && p[mlen] == '=') {
            eq = p + mlen + 1;
            while (*eq == ' ')
                eq++;
            {
                size_t n = 0;
                while (eq[n] && eq[n] != '\n' && eq[n] != '\r' && n + 1 < cap) {
                    out[n] = eq[n];
                    n++;
                }
                out[n] = '\0';
            }
            fclose(fp);
            return out[0] ? 0 : -1;
        }
    }
    fclose(fp);
    return -1;
}

int mime_default_app(const char *mime, char *out, size_t cap)
{
    char user[512];
    if (!mime || !out || cap == 0)
        return -1;
    out[0] = '\0';
    crisp_config_path("mimeapps.list", user, sizeof(user));
    if (lookup_assoc(user, mime, out, cap) == 0)
        return 0;
    if (lookup_assoc("/etc/mime.conf", mime, out, cap) == 0)
        return 0;
    return -1;
}

int crisp_open_file(const char *path)
{
    char mime[48];
    char app[512];
    char *argv[3];

    if (!path)
        return -1;
    if (mime_type_for_path(path, mime, sizeof(mime)) != 0)
        return -1;
    if (strcmp(mime, "application/x-crisp-exec") == 0) {
        argv[0] = (char *)path;
        argv[1] = 0;
        return crisp_spawn(path, 1, argv, 0);
    }
    if (mime_default_app(mime, app, sizeof(app)) != 0)
        snprintf(app, sizeof(app), "/bin/edit");
    if (strcmp(app, "/bin/crisp-text-edit") == 0 || strcmp(app, "/bin/editor") == 0)
        return ui_app_launch_arg("/bin/crisp-text-edit", path);
    if (strcmp(app, "/bin/edit") == 0) {
        if (ui_app_launch_arg("/bin/crisp-text-edit", path) == 0)
            return 0;
        argv[0] = app;
        argv[1] = (char *)path;
        argv[2] = 0;
        return crisp_spawn(app, 2, argv, 0);
    }
    if (strcmp(app, "/bin/sh") == 0 || strcmp(app, "/bin/cat") == 0) {
        argv[0] = app;
        argv[1] = (char *)path;
        argv[2] = 0;
        return crisp_spawn(app, 2, argv, 0);
    }
    return ui_app_launch_arg(app, path);
}

int crisp_config_get_int(const char *path, const char *key,
                         int def, int min_v, int max_v)
{
    char val[32];
    int v;
    if (!path || !key)
        return def;
    if (crisp_config_get(path, key, val, sizeof(val)) != 0 || !val[0])
        return def;
    v = atoi(val);
    if (v < min_v) v = min_v;
    if (v > max_v) v = max_v;
    return v;
}

void crisp_config_get_str(const char *path, const char *key,
                          char *out, size_t cap, const char *def)
{
    if (!out || cap == 0)
        return;
    if (path && key && crisp_config_get(path, key, out, cap) == 0 && out[0])
        return;
    if (def) {
        strncpy(out, def, cap - 1);
        out[cap - 1] = '\0';
    } else {
        out[0] = '\0';
    }
}

/*
 * /apps/bin/crisp-disk — Disk Utility for the crisp OS
 *
 * Formats, images, ejects, and tests disks through the shared disk API.
 * crispfs is offered on every floppy, hard disk, and image.
 */
#include <crisp_user.h>
#include <crisp_gui.h>
#include <crisp_disk.h>
#include <crisp_help.h>
#include <stdio.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>

enum {
    CMD_CLOSE = 1,
    CMD_FORMAT,
    CMD_MOUNT_IMG,
    CMD_WRITE_IMG,
    CMD_READ_IMG,
    CMD_EJECT,
    CMD_TEST
};

static const ui_menu_item_t g_file_items[] = {
    { CMD_FORMAT, 0, "Format", 0, 0, 0, 0 },
    { CMD_MOUNT_IMG, 0, "Mount Image", 0, 0, 0, 0 },
    { CMD_WRITE_IMG, 0, "Write Image", 0, 0, 0, 0 },
    { CMD_READ_IMG, 0, "Read to Image", 0, 0, 0, 0 },
    { CMD_EJECT, 0, "Eject", 0, 0, 0, 0 },
    { CMD_TEST, 0, "Read/Write Test", 0, 0, 0, 0 },
    { 0, UI_MI_SEPARATOR, 0, 0, 0, 0, 0 },
    { CMD_CLOSE, 0, "Close", 'w', UI_MOD_CMD, 0, 0 }
};
static const ui_menu_t g_menus[] = {
    { "Disk", g_file_items, 8 }
};

static int g_win;
static disk_info_t g_disks[16];
static int g_ndisks;
static const char *g_disk_labels[16];
static char g_disk_text[16][48];
static ui_list_t g_disk_list;
static const char *g_fs_labels[8];
static char g_fs_text[8][16];
static int g_nfs;
static ui_list_t g_fs_list;
static ui_textfield_t g_label_tf;
static char g_label_buf[32];
static ui_button_t g_fmt_btn = { "Format", UI_W_DEFAULT, 0, 0 };
static ui_button_t g_eject_btn = { "Eject", 0, 0, 0 };
static ui_button_t g_img_btn = { "Mount Image", 0, 0, 0 };
static ui_button_t g_test_btn = { "Test", 0, 0, 0 };
static char g_status[96];

static void draw(void);
static disk_info_t *selected_disk(void);
static void layout(const gfx_rect_t *c, gfx_rect_t *disks, gfx_rect_t *fs,
                   gfx_rect_t *label, gfx_rect_t *fmt, gfx_rect_t *eject,
                   gfx_rect_t *img, gfx_rect_t *test);

static int fs_allowed(const char *fs, uint32_t sectors)
{
    if (!fs)
        return 0;
    if (!strcmp(fs, "crispfs"))
        return 1;
    if (!strcmp(fs, "fat") || !strcmp(fs, "fat12"))
        return sectors > 0 && sectors <= 2880U;
    if (!strcmp(fs, "hfs"))
        return sectors == 1600U || sectors == 2880U;
    if (!strcmp(fs, "hfs+"))
        return sectors > 2880U;
    return 0;
}

static void refresh_fs_choices(void)
{
    fs_type_info_t types[8];
    int n, i, p = 0;
    uint32_t secs = 0;

    if (g_disk_list.selected >= 0 && g_disk_list.selected < g_ndisks)
        secs = g_disks[g_disk_list.selected].sectors;
    n = disk_fstypes(types, 8);
    for (i = 0; i < n && p < 8; i++) {
        if (!types[i].can_format || !fs_allowed(types[i].name, secs))
            continue;
        strncpy(g_fs_text[p], types[i].name, sizeof(g_fs_text[p]) - 1);
        g_fs_text[p][sizeof(g_fs_text[p]) - 1] = '\0';
        g_fs_labels[p] = g_fs_text[p];
        p++;
    }
    g_nfs = p;
    g_fs_list.items = g_fs_labels;
    g_fs_list.count = (int16_t)g_nfs;
    if (g_fs_list.selected < 0 || g_fs_list.selected >= g_nfs)
        g_fs_list.selected = g_nfs ? 0 : -1;
}

static int disk_can_format(const disk_info_t *d)
{
    if (!d || !d->present)
        return 0;
    if (!strcmp(d->name, "root") || !strcmp(d->name, "hdroot") ||
        !strcmp(d->name, "boot") || !strcmp(d->name, "sd0"))
        return 0;
    return 1;
}

static void update_format_button(void)
{
    disk_info_t *d = selected_disk();

    if (disk_can_format(d) && g_nfs > 0)
        g_fmt_btn.flags = UI_W_DEFAULT;
    else
        g_fmt_btn.flags = UI_W_DEFAULT | UI_W_DISABLED;
}

static void select_disk_name(const char *name)
{
    int i;

    if (!name || !name[0])
        return;
    for (i = 0; i < g_ndisks; i++) {
        if (!strcmp(g_disks[i].name, name)) {
            g_disk_list.selected = i;
            return;
        }
    }
}

static void select_preferred_disk(void)
{
    int i;

    for (i = 0; i < g_ndisks; i++) {
        if (!strcmp(g_disks[i].name, "fd0") && g_disks[i].present) {
            g_disk_list.selected = i;
            return;
        }
    }
    for (i = 0; i < g_ndisks; i++) {
        if (disk_can_format(&g_disks[i])) {
            g_disk_list.selected = i;
            return;
        }
    }
}

static void fill_disk_line(int i, const char *fs)
{
    const char *kind = g_disks[i].image ? "image" :
                       (g_disks[i].removable ? "floppy" : "disk");

    snprintf(g_disk_text[i], sizeof(g_disk_text[i]), "%s  %s  %luK  %s",
             g_disks[i].name, kind,
             (unsigned long)(g_disks[i].sectors / 2U),
             fs && fs[0] ? fs : (g_disks[i].present ? "blank" : "empty"));
    g_disk_labels[i] = g_disk_text[i];
}

static void refresh_disks(void)
{
    vol_info_t vols[16];
    int nvol, i, v;
    int keep = g_disk_list.selected;
    int need_probe[16];

    g_fmt_btn.flags = UI_W_DEFAULT | UI_W_DISABLED;
    strcpy(g_status, "Loading disks...");
    ui_busy_begin("Loading disks...", UI_BUSY_CRITICAL);
    g_ndisks = disk_list(g_disks, 16);
    if (g_ndisks < 0)
        g_ndisks = 0;
    nvol = vol_list(vols, 16);
    if (nvol < 0)
        nvol = 0;
    for (i = 0; i < g_ndisks; i++) {
        char fs[12];

        fs[0] = '\0';
        need_probe[i] = 0;
        if (!g_disks[i].present) {
            fill_disk_line(i, fs);
            continue;
        }
        for (v = 0; v < nvol; v++) {
            if (!strcmp(vols[v].dev, g_disks[i].name) && vols[v].type[0]) {
                strncpy(fs, vols[v].type, sizeof(fs) - 1);
                fs[sizeof(fs) - 1] = '\0';
                break;
            }
        }
        if (!fs[0] && strcmp(g_disks[i].name, "sd0") != 0)
            need_probe[i] = 1;
        fill_disk_line(i, fs[0] ? fs : (need_probe[i] ? "..." : "disk"));
    }
    g_disk_list.items = g_disk_labels;
    g_disk_list.count = (int16_t)g_ndisks;
    g_disk_list.selected = keep;
    if (g_disk_list.selected < 0 || g_disk_list.selected >= g_ndisks)
        g_disk_list.selected = g_ndisks ? 0 : -1;
    refresh_fs_choices();
    draw();

    for (i = 0; i < g_ndisks; i++) {
        char fs[12];

        if (!need_probe[i])
            continue;
        ui_busy_update("Checking disks...");
        fs[0] = '\0';
        disk_probe(g_disks[i].name, fs, sizeof(fs));
        fill_disk_line(i, fs);
        draw();
    }
    strcpy(g_status, "crispfs is available on every drive.");
    ui_busy_end();
    update_format_button();
}

static disk_info_t *selected_disk(void)
{
    if (g_disk_list.selected < 0 || g_disk_list.selected >= g_ndisks)
        return 0;
    return &g_disks[g_disk_list.selected];
}

static int unmount_dev(const char *dev)
{
    vol_info_t vols[16];
    int n, i;

    n = vol_list(vols, 16);
    for (i = 0; i < n; i++) {
        if (!strcmp(vols[i].dev, dev) && strcmp(vols[i].path, "/") != 0) {
            if (umount(vols[i].path) != 0)
                return -1;
        }
    }
    return 0;
}

static void draw_side(void)
{
    gfx_rect_t c, disks, fs, label, fmt, eject, img, test;

    if (ui_win_content(g_win, &c) != 0) {
        ui_win_invalidate(g_win, 0);
        return;
    }
    layout(&c, &disks, &fs, &label, &fmt, &eject, &img, &test);
    if (ui_win_begin_scroll(g_win) == 0) {
        ui_w_list_draw(&fs, &g_fs_list);
        ui_w_textfield_draw(&label, &g_label_tf);
        ui_w_button_draw(&fmt, &g_fmt_btn);
        ui_w_button_draw(&eject, &g_eject_btn);
        ui_w_button_draw(&img, &g_img_btn);
        ui_w_button_draw(&test, &g_test_btn);
        gfx_draw_text(8, (int16_t)(c.h - 16), g_status);
        ui_win_end_draw();
    } else {
        ui_win_invalidate(g_win, 0);
    }
}

static void do_format(void)
{
    disk_info_t *d = selected_disk();
    char msg[128];
    const char *fs;

    if (!d || !d->present) {
        ui_alert("Disk Utility", "Select a disk that is present.");
        return;
    }
    if (!disk_can_format(d)) {
        ui_alert("Disk Utility", "That disk cannot be formatted.");
        return;
    }
    if (g_fs_list.selected < 0 || g_fs_list.selected >= g_nfs) {
        ui_alert("Disk Utility", "Choose a filesystem.");
        return;
    }
    fs = g_fs_text[g_fs_list.selected];
    snprintf(msg, sizeof(msg), "Erase %s and format it as %s?", d->name, fs);
    if (!ui_confirm("Format", msg))
        return;
    ui_busy_begin("Formatting disk...", UI_BUSY_CRITICAL);
    if (unmount_dev(d->name) != 0) {
        ui_busy_end();
        ui_alert("Disk Utility", "Could not unmount that disk.");
        return;
    }
    if (disk_format(d->name, fs, g_label_buf[0] ? g_label_buf : d->name) != 0) {
        ui_busy_end();
        ui_alert("Disk Utility", "Format failed.");
        return;
    }
    disk_automount();
    ui_busy_end();
    snprintf(g_status, sizeof(g_status), "Formatted %s as %s.", d->name, fs);
    refresh_disks();
}

static void do_eject(void)
{
    disk_info_t *d = selected_disk();
    vol_info_t vols[16];
    int n, i;

    if (!d)
        return;
    if (!d->image && d->name[0] == 'f' && d->name[1] == 'd') {
        if (!d->present) {
            ui_alert("Disk Utility", "That drive is empty.");
            return;
        }
        disk_eject_ui(d->name);
        refresh_disks();
        return;
    }
    n = vol_list(vols, 16);
    for (i = 0; i < n; i++) {
        if (!strcmp(vols[i].dev, d->name)) {
            if (vol_eject(vols[i].path) != 0)
                ui_alert("Disk Utility", "Could not eject that disk.");
            refresh_disks();
            return;
        }
    }
    ui_alert("Disk Utility", "That disk is not mounted.");
}

static void do_mount_image(void)
{
    char path[128];

    path[0] = '\0';
    if (ui_open_file(path, (int)sizeof(path)) != 0 || !path[0])
        return;
    if (disk_image_attach(path, 0) != 0) {
        ui_alert("Disk Utility", "Could not mount that image.");
        return;
    }
    snprintf(g_status, sizeof(g_status), "Mounted image.");
    refresh_disks();
}

static void do_write_image(void)
{
    disk_info_t *d = selected_disk();
    char path[128];
    struct stat st;

    if (!d || !d->present) {
        ui_alert("Disk Utility", "Select a target disk.");
        return;
    }
    path[0] = '\0';
    if (ui_open_file(path, (int)sizeof(path)) != 0 || !path[0])
        return;
    if (stat(path, &st) != 0 || (uint32_t)st.st_size / 512U != d->sectors) {
        ui_alert("Disk Utility", "Image size must match the disk.");
        return;
    }
    if (!ui_confirm("Write Image", "Erase the disk and write this image?"))
        return;
    if (unmount_dev(d->name) != 0) {
        ui_alert("Disk Utility", "Could not unmount that disk.");
        return;
    }
    if (disk_image_write(path, d->name) != 0) {
        ui_alert("Disk Utility", "Image write failed.");
        return;
    }
    disk_automount();
    snprintf(g_status, sizeof(g_status), "Wrote image to %s.", d->name);
    refresh_disks();
}

static void do_read_image(void)
{
    disk_info_t *d = selected_disk();
    char path[128];

    if (!d || !d->present) {
        ui_alert("Disk Utility", "Select a disk to read.");
        return;
    }
    path[0] = '\0';
    if (ui_save_file(path, (int)sizeof(path)) != 0 || !path[0])
        return;
    if (disk_image_read(d->name, path) != 0) {
        ui_alert("Disk Utility", "Could not read the disk to an image.");
        return;
    }
    snprintf(g_status, sizeof(g_status), "Saved image.");
}

static void do_test(void)
{
    disk_info_t *d = selected_disk();
    vol_info_t vols[16];
    char path[80];
    int n, i, fd;
    char wbuf[512], rbuf[512];
    int found = 0;

    if (!d || !d->present) {
        ui_alert("Disk Utility", "Select a disk to test.");
        return;
    }
    disk_automount();
    n = vol_list(vols, 16);
    for (i = 0; i < n; i++) {
        if (!strcmp(vols[i].dev, d->name)) {
            snprintf(path, sizeof(path), "%s/.crisp-disk-test", vols[i].path);
            found = 1;
            break;
        }
    }
    if (!found) {
        ui_alert("Disk Utility", "Mount the disk before testing.");
        return;
    }
    memset(wbuf, 0xA5, sizeof(wbuf));
    fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0 || write(fd, wbuf, sizeof(wbuf)) != (int)sizeof(wbuf)) {
        if (fd >= 0)
            close(fd);
        ui_alert("Disk Utility", "Write test failed.");
        return;
    }
    close(fd);
    fd = open(path, O_RDONLY);
    if (fd < 0 || read(fd, rbuf, sizeof(rbuf)) != (int)sizeof(rbuf) ||
        memcmp(wbuf, rbuf, sizeof(wbuf)) != 0) {
        if (fd >= 0)
            close(fd);
        unlink(path);
        ui_alert("Disk Utility", "Read-back test failed.");
        return;
    }
    close(fd);
    unlink(path);
    snprintf(g_status, sizeof(g_status), "Read/write test passed.");
    ui_alert("Disk Utility", "Read/write test passed.");
}

static void layout(const gfx_rect_t *c, gfx_rect_t *disks, gfx_rect_t *fs,
                   gfx_rect_t *label, gfx_rect_t *fmt, gfx_rect_t *eject,
                   gfx_rect_t *img, gfx_rect_t *test)
{
    disks->x = 8;
    disks->y = 8;
    disks->w = (int16_t)(c->w / 2 - 12);
    disks->h = (int16_t)(c->h - 56);
    fs->x = (int16_t)(c->w / 2 + 4);
    fs->y = 8;
    fs->w = (int16_t)(c->w / 2 - 12);
    fs->h = 72;
    label->x = fs->x;
    label->y = 88;
    label->w = fs->w;
    label->h = 18;
    fmt->x = fs->x;
    fmt->y = 116;
    fmt->w = 70;
    fmt->h = 18;
    eject->x = (int16_t)(fs->x + 76);
    eject->y = 116;
    eject->w = 60;
    eject->h = 18;
    img->x = fs->x;
    img->y = 140;
    img->w = 100;
    img->h = 18;
    test->x = (int16_t)(fs->x + 106);
    test->y = 140;
    test->w = 50;
    test->h = 18;
}

static void draw(void)
{
    gfx_rect_t c, disks, fs, label, fmt, eject, img, test;

    if (ui_win_begin_draw(g_win) != 0)
        return;
    if (ui_win_content(g_win, &c) != 0) {
        ui_win_end_draw();
        return;
    }
    do {
        gfx_rect_t fill = { 0, 0, c.w, c.h };
        gfx_fill_rect(&fill, GFX_PAT_WHITE);
        layout(&c, &disks, &fs, &label, &fmt, &eject, &img, &test);
        ui_w_list_draw(&disks, &g_disk_list);
        ui_w_list_draw(&fs, &g_fs_list);
        ui_w_textfield_draw(&label, &g_label_tf);
        ui_w_button_draw(&fmt, &g_fmt_btn);
        ui_w_button_draw(&eject, &g_eject_btn);
        ui_w_button_draw(&img, &g_img_btn);
        ui_w_button_draw(&test, &g_test_btn);
        gfx_draw_text(8, (int16_t)(c.h - 16), g_status);
    } while (ui_win_more_draw(g_win));
    ui_win_end_draw();
}

static void handle_cmd(int cmd)
{
    if (cmd == CMD_CLOSE)
        ui_win_destroy(g_win);
    else if (cmd == CMD_FORMAT)
        do_format();
    else if (cmd == CMD_MOUNT_IMG)
        do_mount_image();
    else if (cmd == CMD_WRITE_IMG)
        do_write_image();
    else if (cmd == CMD_READ_IMG)
        do_read_image();
    else if (cmd == CMD_EJECT)
        do_eject();
    else if (cmd == CMD_TEST)
        do_test();
}

int main(int argc, char **argv)
{
    ui_win_desc_t d;
    ui_event_t ev;

    if (crisp_maybe_help(argc, argv, "crisp-disk"))
        return 0;
    if (ui_init() != 0)
        return 1;
    memset(&d, 0, sizeof(d));
    d.type = UI_WIN_DOCUMENT;
    d.flags = UI_WF_CUSTOM | UI_WF_TITLEBAR | UI_WF_CLOSE_BTN |
              UI_WF_RESIZABLE | UI_WF_MOVABLE | UI_WF_BORDER | UI_WF_SHADOW;
    d.x = 40;
    d.y = 30;
    d.w = 420;
    d.h = 240;
    d.min_w = 360;
    d.min_h = 200;
    d.title = "Disk Utility";
    g_win = ui_win_create(&d);
    if (g_win < 0) {
        ui_shutdown();
        return 1;
    }
    ui_win_set_menu(g_win, g_menus, 1, 0);
    memset(&g_disk_list, 0, sizeof(g_disk_list));
    memset(&g_fs_list, 0, sizeof(g_fs_list));
    g_disk_list.selected = 0;
    g_fs_list.selected = 0;
    memset(&g_label_tf, 0, sizeof(g_label_tf));
    g_label_tf.buf = g_label_buf;
    g_label_tf.cap = sizeof(g_label_buf);
    g_label_tf.placeholder = "Volume name";
    strcpy(g_label_buf, "untitled");
    g_label_tf.len = (uint16_t)strlen(g_label_buf);
    strcpy(g_status, "Loading disks...");
    g_fmt_btn.flags = UI_W_DEFAULT | UI_W_DISABLED;
    draw();
    refresh_disks();
    if (argc >= 2 && argv[1] && argv[1][0] && strcmp(argv[1], "--help") != 0)
        select_disk_name(argv[1]);
    else
        select_preferred_disk();
    refresh_fs_choices();
    update_format_button();
    draw();

    while (ui_wait_event(&ev) > 0) {
        gfx_rect_t c, disks, fs, label, fmt, eject, img, test;
        if (ev.type == UI_EV_CLOSE)
            break;
        if (ev.type == UI_EV_REDRAW || ev.type == UI_EV_RESIZE) {
            draw();
            continue;
        }
        if (ev.type == UI_EV_OPEN) {
            char arg[32];
            if (ui_app_open_arg(arg, (int)sizeof(arg)) > 0 && arg[0]) {
                refresh_disks();
                select_disk_name(arg);
                refresh_fs_choices();
                update_format_button();
            }
            draw();
            continue;
        }
        if (ev.type == UI_EV_MENU) {
            handle_cmd(ev.key);
            draw();
            continue;
        }
        if (ui_win_content(g_win, &c) != 0)
            continue;
        layout(&c, &disks, &fs, &label, &fmt, &eject, &img, &test);
        if (ui_w_list_event(&disks, &g_disk_list, &ev)) {
            refresh_fs_choices();
            update_format_button();
            draw_side();
            continue;
        }
        if (ui_w_list_event(&fs, &g_fs_list, &ev)) {
            update_format_button();
            draw_side();
            continue;
        }
        if (ui_w_textfield_event(&label, &g_label_tf, &ev))
            continue;
        if (ui_w_button_event(&fmt, &g_fmt_btn, &ev)) {
            do_format();
            draw();
            continue;
        }
        if (ui_w_button_event(&eject, &g_eject_btn, &ev)) {
            do_eject();
            draw();
            continue;
        }
        if (ui_w_button_event(&img, &g_img_btn, &ev)) {
            do_mount_image();
            draw();
            continue;
        }
        if (ui_w_button_event(&test, &g_test_btn, &ev)) {
            do_test();
            draw();
            continue;
        }
    }
    ui_shutdown();
    return 0;
}

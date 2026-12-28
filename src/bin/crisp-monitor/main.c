/*
 * /bin/monitor — CPU, RAM, process table, and disk usage
 */
#include <crisp_user.h>
#include <crisp_gui.h>
#include <crisp_desktop.h>
#include <crisp_help.h>
#include <stdio.h>
#include <string.h>
#include <signal.h>
#include <sys/stat.h>

enum { TAB_CPU = 0, TAB_RAM, TAB_PROC, TAB_DISK, TAB_COUNT };
enum { CMD_CLOSE = 1, TIMER_REFRESH = 1 };

static const char *const g_tab_labs[] = { "CPU", "RAM", "Proc", "Disk" };
static const ui_menu_item_t g_file_items[] = {
    { CMD_CLOSE, 0, "Close", 'w', UI_MOD_CMD, 0, 0 }
};
static const ui_menu_t g_menus[] = {
    { "File", g_file_items, 1 }
};

static int g_win;
static ui_tabs_t g_tabs;
static ui_table_t g_table;
static ui_progress_t g_ram;
static ui_button_t g_kill = { "Kill", 0, 0, 0 };
static sys_procinfo_t g_procs[16];
static int g_nproc;
static const char *g_cells[16 * 4];
static char g_pid[16][8];
static char g_name[16][16];
static char g_ticks[16][12];
static char g_ram_s[16][12];
static const char *g_headers[] = { "PID", "Name", "Ticks", "RAM" };
static uint32_t g_last_ticks;
static uint32_t g_busy;
static char g_cpu_line[40];
static uint32_t g_ram_total_b;
static uint32_t g_ram_used_b;
static uint32_t g_ram_free_b;
static char g_disk_line[48];
static char g_disk2[48];

static const char *state_name(uint8_t st)
{
    if (st == 1) return "run";
    if (st == 2) return "run";
    if (st == 3) return "sleep";
    if (st == 4) return "zombie";
    return "?";
}

static int proc_cmp(const sys_procinfo_t *a, const sys_procinfo_t *b)
{
    int d = 0;
    if (g_table.sort_col == 1) {
        d = strcasecmp(a->name, b->name);
    } else if (g_table.sort_col == 2) {
        d = (a->ticks < b->ticks) ? -1 : (a->ticks > b->ticks ? 1 : 0);
    } else if (g_table.sort_col == 3) {
        d = (a->ram < b->ram) ? -1 : (a->ram > b->ram ? 1 : 0);
    } else {
        d = (a->pid < b->pid) ? -1 : (a->pid > b->pid ? 1 : 0);
    }
    if (d == 0)
        d = (a->pid < b->pid) ? -1 : (a->pid > b->pid ? 1 : 0);
    return g_table.sort_desc ? -d : d;
}

static void rebuild_proc_cells(uint16_t keep_pid)
{
    int i, j;
    int new_sel = g_table.selected;

    for (i = 1; i < g_nproc; i++) {
        sys_procinfo_t cur = g_procs[i];
        j = i - 1;
        while (j >= 0 && proc_cmp(&g_procs[j], &cur) > 0) {
            g_procs[j + 1] = g_procs[j];
            j--;
        }
        g_procs[j + 1] = cur;
    }

    for (i = 0; i < g_nproc; i++) {
        snprintf(g_pid[i], sizeof(g_pid[i]), "%u", (unsigned)g_procs[i].pid);
        strncpy(g_name[i], g_procs[i].name, sizeof(g_name[i]) - 1);
        g_name[i][sizeof(g_name[i]) - 1] = '\0';
        snprintf(g_ticks[i], sizeof(g_ticks[i]), "%lu", (unsigned long)g_procs[i].ticks);
        snprintf(g_ram_s[i], sizeof(g_ram_s[i]), "%lu", (unsigned long)g_procs[i].ram);
        g_cells[i * 4 + 0] = g_pid[i];
        g_cells[i * 4 + 1] = g_name[i];
        g_cells[i * 4 + 2] = g_ticks[i];
        g_cells[i * 4 + 3] = g_ram_s[i];
        if (keep_pid && g_procs[i].pid == keep_pid)
            new_sel = i;
        (void)state_name(g_procs[i].state);
    }
    g_table.cells = g_cells;
    g_table.rows = (int16_t)g_nproc;
    if (new_sel >= g_nproc)
        new_sel = g_nproc > 0 ? g_nproc - 1 : 0;
    if (new_sel < 0)
        new_sel = 0;
    g_table.selected = (int16_t)new_sel;
}

static void refresh(void)
{
    sys_meminfo_t mi;
    struct statfs sfs;
    uint32_t now = get_ticks();
    uint32_t sum = 0;
    uint16_t keep_pid = 0;
    int i;

    if (g_table.selected >= 0 && g_table.selected < g_nproc)
        keep_pid = g_procs[g_table.selected].pid;

    g_nproc = crisp_proc_list(g_procs, 16);
    if (g_nproc < 0)
        g_nproc = 0;
    for (i = 0; i < g_nproc; i++)
        sum += g_procs[i].ticks;
    rebuild_proc_cells(keep_pid);

    if (g_last_ticks > 0 && now > g_last_ticks) {
        uint32_t dt = now - g_last_ticks;
        uint32_t db = sum > g_busy ? sum - g_busy : 0;
        uint32_t pct = dt ? (db * 100U) / dt : 0;
        if (pct > 100)
            pct = 100;
        snprintf(g_cpu_line, sizeof(g_cpu_line), "Busy %lu%%  idle %lu%%",
                 (unsigned long)pct, (unsigned long)(100U - pct));
    } else {
        snprintf(g_cpu_line, sizeof(g_cpu_line), "Ticks %lu", (unsigned long)now);
    }
    g_last_ticks = now;
    g_busy = sum;

    memset(&mi, 0, sizeof(mi));
    meminfo(&mi);
    g_ram.max = (int32_t)(mi.total_bytes ? mi.total_bytes : 1);
    g_ram.value = (int32_t)mi.used_bytes;
    g_ram_total_b = mi.total_bytes;
    g_ram_used_b = mi.used_bytes;
    g_ram_free_b = mi.free_bytes;

    memset(&sfs, 0, sizeof(sfs));
    if (statfs("/", &sfs) == 0) {
        snprintf(g_disk_line, sizeof(g_disk_line), "/  %s  %lu/%lu blocks",
                 sfs.f_fsname, (unsigned long)(sfs.f_blocks - sfs.f_bfree),
                 (unsigned long)sfs.f_blocks);
    } else {
        strcpy(g_disk_line, "/  (statfs failed)");
    }
    memset(&sfs, 0, sizeof(sfs));
    if (statfs("/home", &sfs) == 0) {
        snprintf(g_disk2, sizeof(g_disk2), "/home  %s  %lu/%lu blocks",
                 sfs.f_fsname, (unsigned long)(sfs.f_blocks - sfs.f_bfree),
                 (unsigned long)sfs.f_blocks);
    } else {
        strcpy(g_disk2, "/home  (not mounted)");
    }
}

static int max3(int a, int b, int c)
{
    if (b > a)
        a = b;
    if (c > a)
        a = c;
    return a;
}

static int kb_width(uint32_t bytes)
{
    char s[12];
    snprintf(s, sizeof(s), "%lu", (unsigned long)(bytes / 1024UL));
    return gfx_measure_text(s);
}

static int byte_width(uint32_t bytes)
{
    char s[16];
    snprintf(s, sizeof(s), "%lu", (unsigned long)bytes);
    return gfx_measure_text(s);
}

static void draw_ram_row(int x, int y, const char *label, uint32_t bytes,
                         int kb_right, int unit_x, int num_right)
{
    char kb[12];
    char num[16];

    snprintf(kb, sizeof(kb), "%lu", (unsigned long)(bytes / 1024UL));
    snprintf(num, sizeof(num), "%lu", (unsigned long)bytes);
    gfx_draw_text(x, y, label);
    gfx_draw_text(kb_right - gfx_measure_text(kb), y, kb);
    gfx_draw_text(unit_x, y, "KB");
    gfx_draw_text(num_right - gfx_measure_text(num), y, num);
    gfx_draw_text(num_right, y, " bytes");
}

static void draw_ram_rows(int x, int y)
{
    int gap = 6;
    int label_w = gfx_measure_text("Total:");
    int kb_w = max3(kb_width(g_ram_total_b), kb_width(g_ram_used_b),
                    kb_width(g_ram_free_b));
    int num_w = max3(byte_width(g_ram_total_b), byte_width(g_ram_used_b),
                     byte_width(g_ram_free_b));
    int kb_right = x + label_w + gap + kb_w;
    int unit_x = kb_right + gap;
    int num_right = unit_x + gfx_measure_text("KB") + gap + gap + num_w;

    draw_ram_row(x, y, "Total:", g_ram_total_b, kb_right, unit_x, num_right);
    draw_ram_row(x, y + 16, "Used:", g_ram_used_b, kb_right, unit_x, num_right);
    draw_ram_row(x, y + 32, "Free:", g_ram_free_b, kb_right, unit_x, num_right);
}

static void layout(const gfx_rect_t *c, gfx_rect_t *tabs, gfx_rect_t *page, gfx_rect_t *killb)
{
    gfx_rect_t rem = *c;
    *tabs = gfx_rect_split_top(&rem, 18, 4);
    *killb = gfx_rect_split_bottom(&rem, 18, 4);
    killb->w = 56;
    *page = rem;
}

static void draw(void)
{
    gfx_rect_t c, tabs, page, killb;

    if (ui_win_begin_draw(g_win) != 0)
        return;
    if (ui_win_content(g_win, &c) != 0) {
        ui_win_end_draw();
        return;
    }
    do {
        layout(&c, &tabs, &page, &killb);
        ui_w_tabs_draw(&tabs, &g_tabs);
        if (g_tabs.selected == TAB_CPU) {
            gfx_draw_header(page.x, page.y, "CPU");
            gfx_draw_text(page.x, page.y + 20, g_cpu_line);
            gfx_draw_text(page.x, page.y + 36, "Busy ticks vs wall ticks.");
        } else if (g_tabs.selected == TAB_RAM) {
            gfx_rect_t bar = page;
            gfx_draw_header(page.x, page.y, "RAM");
            draw_ram_rows(page.x, page.y + 20);
            bar.y = (int16_t)(page.y + 72);
            bar.h = 14;
            ui_w_progress_draw(&bar, &g_ram);
        } else if (g_tabs.selected == TAB_PROC) {
            ui_w_table_draw(&page, &g_table);
            ui_w_button_draw(&killb, &g_kill);
        } else {
            gfx_draw_header(page.x, page.y, "Disk");
            gfx_draw_text(page.x, page.y + 20, g_disk_line);
            gfx_draw_text(page.x, page.y + 36, g_disk2);
        }
    } while (ui_win_more_draw(g_win));
    ui_win_end_draw();
}

int main(int argc, char **argv)
{
    ui_win_desc_t d;
    ui_event_t ev;
    gfx_rect_t wa, c, tabs, page, killb;

    if (crisp_maybe_help(argc, argv, "monitor"))
        return 0;
    if (ui_init() != 0)
        return 1;
    ui_get_work_area(&wa);

    memset(&g_tabs, 0, sizeof(g_tabs));
    g_tabs.labels = g_tab_labs;
    g_tabs.count = TAB_COUNT;
    memset(&g_table, 0, sizeof(g_table));
    g_table.headers = g_headers;
    g_table.cols = 4;
    g_table.selected = 0;
    g_table.flags = UI_W_SORTABLE;
    g_table.sort_col = 0;
    g_table.sort_desc = 0;
    g_table.sort_desc_mask = (1U << 2) | (1U << 3); /* Ticks & RAM default descending */
    memset(&g_ram, 0, sizeof(g_ram));
    refresh();

    memset(&d, 0, sizeof(d));
    d.type = UI_WIN_SETTINGS;
    d.x = (int16_t)(wa.x + 36);
    d.y = (int16_t)(wa.y + 20);
    d.w = 320;
    d.h = 220;
    d.title = "Monitor";
    ui_win_geom_restore(&d, "monitor");
    g_win = ui_win_create(&d);
    if (g_win < 0) {
        ui_shutdown();
        return 1;
    }
    ui_win_set_icon(g_win, crisp_app_icon("monitor"));
    ui_win_geom_watch(g_win, "monitor");
    ui_win_geom_apply(g_win, "monitor");
    ui_win_set_menu(g_win, g_menus, 1, 0);
    ui_timer_set(g_win, TIMER_REFRESH, 1000);

    for (;;) {
        if (ui_wait_event(&ev) <= 0)
            continue;
        if (ev.type == UI_EV_CLOSE)
            break;
        if (ev.type == UI_EV_MENU && ev.key == CMD_CLOSE)
            break;
        if (ev.type == UI_EV_TIMER && ev.key == TIMER_REFRESH) {
            refresh();
            ui_timer_set(g_win, TIMER_REFRESH, 1000);
            ui_win_invalidate(g_win, 0);
            continue;
        }
        if (ev.type == UI_EV_REDRAW) {
            draw();
            continue;
        }
        if (ui_win_content(g_win, &c) != 0)
            continue;
        layout(&c, &tabs, &page, &killb);
        if (ui_w_tabs_event(&tabs, &g_tabs, &ev)) {
            ui_win_invalidate(g_win, 0);
            continue;
        }
        if (g_tabs.selected == TAB_PROC) {
            int32_t old_pos = g_table.sb.pos;
            int16_t old_sel = g_table.selected;
            int tr = ui_w_table_event(&page, &g_table, &ev);
            if (tr == UI_TABLE_EV_SORT) {
                uint16_t keep = (g_table.selected >= 0 && g_table.selected < g_nproc)
                                    ? g_procs[g_table.selected].pid : 0;
                rebuild_proc_cells(keep);
                ui_win_invalidate(g_win, &page);
                continue;
            }
            if (tr == 1 && g_table.selected == old_sel && g_table.sb.pos != old_pos)
                continue;
            if (tr) {
                ui_win_invalidate(g_win, &page);
                continue;
            }
            {
                int br = ui_w_button_event(&killb, &g_kill, &ev);
                if (br == 1) {
                    /* Pressed state is painted by the button API. */
                } else if (br == 2) {
                    if (g_table.selected >= 0 && g_table.selected < g_nproc) {
                        uint16_t pid = g_procs[g_table.selected].pid;
                        if (pid > 1 && pid != (uint16_t)getpid()) {
                            kill((int)pid, SIGTERM);
                            usleep(50000);
                            kill((int)pid, SIGKILL);
                            usleep(20000);
                        }
                    }
                    refresh();
                    ui_win_invalidate(g_win, 0);
                }
            }
        }
    }
    ui_win_destroy(g_win);
    ui_shutdown();
    return 0;
}

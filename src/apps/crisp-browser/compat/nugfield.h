/*
 * Compat shim for ports/nugsurf/src/html.h:
 * Maps Nugget's `struct nf` directly onto Crisp OS's native `ui_textfield_t`
 * so HTML form text controls render and edit via TRAP #1 widgets.
 */
#ifndef CRISP_BROWSER_COMPAT_NUGFIELD_H
#define CRISP_BROWSER_COMPAT_NUGFIELD_H

#include <string.h>
#include <crisp_gui.h>

struct nf {
    ui_textfield_t tf;
};

static inline void nf_init(struct nf *f, char *buf, int cap)
{
    int len;
    if (!f)
        return;
    memset(&f->tf, 0, sizeof(f->tf));
    f->tf.buf = buf;
    f->tf.cap = (uint16_t)(cap > 0 ? cap : 0);
    if (buf && cap > 0) {
        buf[cap - 1] = '\0';
        len = (int)strlen(buf);
        f->tf.len = (uint16_t)len;
        f->tf.cursor = (uint16_t)len;
        f->tf.sel = (uint16_t)len;
    }
}

static inline void nf_set(struct nf *f, const char *s)
{
    int cap, len;
    if (!f || !f->tf.buf || f->tf.cap == 0)
        return;
    cap = (int)f->tf.cap;
    if (!s)
        s = "";
    len = (int)strlen(s);
    if (len >= cap)
        len = cap - 1;
    memcpy(f->tf.buf, s, (size_t)len);
    f->tf.buf[len] = '\0';
    f->tf.len = (uint16_t)len;
    f->tf.cursor = (uint16_t)len;
    f->tf.sel = (uint16_t)len;
    f->tf.scroll_x = 0;
}

#endif /* CRISP_BROWSER_COMPAT_NUGFIELD_H */

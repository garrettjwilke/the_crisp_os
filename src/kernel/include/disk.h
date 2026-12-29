/*
 * the crisp kernel — system-wide disk, volume, image, and format ABI
 */
#ifndef THE_CRISP_DISK_H
#define THE_CRISP_DISK_H

#include <stdint.h>

#define DISKCTL_LIST        1
#define DISKCTL_FSTYPES     2
#define DISKCTL_PROBE       3
#define DISKCTL_FORMAT      4
#define DISKCTL_VOLLIST     5
#define DISKCTL_EJECT       6
#define DISKCTL_IMG_ATTACH  7
#define DISKCTL_IMG_DETACH  8
#define DISKCTL_IMG_WRITE   9
#define DISKCTL_IMG_READ    10
#define DISKCTL_AUTOMOUNT   11
#define DISKCTL_POLL        12
#define DISKCTL_FDDIAG      13
#define DISKCTL_RENAME      14  /* disk_format_req_t: dev and label */
#define DISKCTL_MOUNT       15  /* mount one device under /media */

/* disk_info_t.flags */
#define DISK_F_PROTECTED    1U  /* system disk: never formatted or changed */
#define DISK_F_LOCKED       2U  /* write-protected media */
#define DISK_F_CONTAINER    4U  /* whole disk that holds listed partitions */

/* DISKCTL_EJECT flags and results */
#define DISK_EJECT_FORCE    1U
#define DISK_E_FAIL        (-1)
#define DISK_E_BUSY        (-2)
#define DISK_E_FLUSH       (-3)

/* DISKCTL_POLL flags */
#define DISK_POLL_QUERY     1U  /* sense only; report PENDING instead of mounting */
#define DISK_POLL_RETRY     2U  /* try mounting an unmounted disk again */

#define DISK_MEDIA_NODRIVE  0
#define DISK_MEDIA_EMPTY    1
#define DISK_MEDIA_PENDING  2   /* inserted, not mounted yet */
#define DISK_MEDIA_MOUNTED  3
#define DISK_MEDIA_BLANK    4   /* no Mac format, or no known filesystem */
#define DISK_MEDIA_ERROR    5   /* the disk could not be read or mounted */
#define DISK_MEDIA_IDLE     6   /* present and deliberately left unmounted */
#define DISK_MEDIA_BUSY     7   /* another operation owns the drive */

typedef struct {
    char     dev[12];
    char     path[64];
    char     label[32];
    uint32_t generation;
    uint8_t  state;
    uint8_t  write_protected;
    uint8_t  pad[2];
} disk_poll_t;

/* Floppy diagnostics (fdtest) */
#define FDDIAG_STATUS   1
#define FDDIAG_STATS    2
#define FDDIAG_RESET    3
#define FDDIAG_SEEK     4
#define FDDIAG_READ     5
#define FDDIAG_WRITE    6
#define FDDIAG_SENSE    7
#define FDDIAG_MOTOROFF 8
#define FDDIAG_AUTO     9
#define FDDIAG_WRITE_KEY 0xF0D15C0DUL

#define FD_FAIL_NONE     0
#define FD_FAIL_SEEK     1
#define FD_FAIL_READ     2
#define FD_FAIL_BLANK    3
#define FD_FAIL_WRITE    4
#define FD_FAIL_VERIFY   5
#define FD_FAIL_EJECT    6
#define FD_FAIL_WPROT    7
#define FD_FAIL_NODISK   8

typedef struct {
    uint8_t  drive;
    uint8_t  installed;
    uint8_t  disk_in;
    uint8_t  write_protected;
    uint8_t  motor_on;
    uint8_t  iwm_mode;
    uint8_t  rom_mode;
    uint8_t  via_ora;
    uint8_t  via_ddra;
    uint8_t  radius;
    uint8_t  dirty;
    uint8_t  pad;
    uint16_t sense;       /* bit n = raw level of drive register n */
    int16_t  track;       /* -1 = unknown */
    uint32_t generation;
} fd_status_t;

typedef struct {
    uint32_t senses;
    uint32_t motor_starts;
    uint32_t ready_timeouts;
    uint32_t steps;
    uint32_t seek_errors;
    uint32_t recals;
    uint32_t passes;
    uint32_t read_retries;
    uint32_t no_data;
    uint32_t no_mark;
    uint32_t missed;
    uint32_t bad_header;
    uint32_t bad_gcr;
    uint32_t bad_sum;
    uint32_t bad_trailer;
    uint32_t wrong_track;
    uint32_t read_errors;
    uint32_t blank_tracks;
    uint32_t writes;
    uint32_t write_stalls;
    uint32_t underruns;
    uint32_t verify_fails;
    uint32_t write_errors;
    uint32_t ejects;
    uint32_t eject_errors;
    uint32_t spare_polls;
    uint32_t spare_bytes;
    int32_t  fail_kind;
    int32_t  fail_track;
    int32_t  fail_side;
    int32_t  seen_track;
    int32_t  seen_side;
} fd_stats_t;

typedef struct {
    uint8_t  op;
    uint8_t  drive;
    uint8_t  track;
    uint8_t  side;
    uint32_t arg;
    uint32_t result;      /* bitmask of good sectors, or a count */
    uint32_t crc;
    uint32_t ticks;
    int32_t  rc;
    uint8_t  format;
    uint8_t  sectors;
    uint8_t  head[16];
    uint8_t  pad[2];
} fd_diag_t;

#define DISK_NAME_MAX  12
#define DISK_LABEL_MAX 32
#define DISK_PATH_MAX  64
#define DISK_MAX_FLOPPIES 8

typedef struct {
    char     name[DISK_NAME_MAX];
    char     vendor[28];
    uint32_t sectors;
    uint8_t  removable;
    uint8_t  image;
    uint8_t  present;
    uint8_t  flags;       /* DISK_F_* */
} disk_info_t;

typedef struct {
    char    name[DISK_NAME_MAX];
    uint8_t can_format;
    uint8_t pad[3];
} fs_type_info_t;

typedef struct {
    char    dev[DISK_NAME_MAX];
    char    path[DISK_PATH_MAX];
    char    type[DISK_NAME_MAX];
    char    label[DISK_LABEL_MAX];
    uint8_t ejectable;
    uint8_t removable;
    uint8_t can_rename;   /* the volume name can be changed in place */
    uint8_t pad;
} vol_info_t;

typedef struct {
    char dev[DISK_NAME_MAX];
    char fstype[DISK_NAME_MAX];
    char label[DISK_LABEL_MAX];
} disk_format_req_t;

typedef struct {
    char path[128];
    char name[DISK_NAME_MAX];
} disk_image_req_t;

int disk_ctl(uint32_t cmd, uint32_t a1, uint32_t a2, uint32_t a3);
int disk_automount_all(void);
int disk_automount_fixed(void);

#endif

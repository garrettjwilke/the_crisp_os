/* /bin/stat — the crisp OS coreutil */
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>
#include <crisp_help.h>

int main(int argc, char **argv)
{
    if (crisp_maybe_help(argc, argv, "stat")) return 0;
    if (argc < 2) { printf("usage: stat <path>\n"); return 1; }
    struct stat st;
    if (stat(argv[1], &st) != 0) { printf("stat: %s: not found\n", argv[1]); return 1; }
    printf("  file:  %s\n", argv[1]);
    printf("  inode: %u  mode: 0x%04x  links: %u\n", st.st_ino, st.st_mode, st.st_nlink);
    printf("  size:  %u bytes\n", st.st_size);
    if (S_ISLNK(st.st_mode)) {
        char tgt[512];
        int n = readlink(argv[1], tgt, sizeof(tgt) - 1);
        if (n > 0) { tgt[n] = '\0'; printf("  link:  %s\n", tgt); }
    }
    return 0;
}

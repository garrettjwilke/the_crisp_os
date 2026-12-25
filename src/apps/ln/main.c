/* /bin/ln — the crisp OS coreutil */
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <crisp_help.h>

int main(int argc, char **argv)
{
    if (crisp_maybe_help(argc, argv, "ln")) return 0;
    if (argc == 3 && strcmp(argv[1], "-s") != 0) {
        printf("ln: hard links are not supported; use ln -s\n");
        return 1;
    }
    if (argc < 4 || strcmp(argv[1], "-s") != 0) {
        printf("usage: ln -s <target> <link>\n");
        return 1;
    }
    if (symlink(argv[2], argv[3]) != 0) {
        printf("ln: cannot create %s\n", argv[3]);
        return 1;
    }
    return 0;
}

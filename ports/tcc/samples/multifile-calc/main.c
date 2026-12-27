/*
 * multifile-calc — demonstrates multi-file compilation (tcc -c + link)
 *
 * Usage:
 *   ./multifile-calc              (runs built-in self-test)
 *   ./multifile-calc 12 + 30      (evaluates +, -, *, /, gcd, pow)
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ops.h"

int main(int argc, char **argv)
{
    if (argc == 4) {
        int a = atoi(argv[1]);
        const char *op = argv[2];
        int b = atoi(argv[3]);
        int err = 0;
        if (strcmp(op, "+") == 0) { printf("%d\n", calc_add(a, b)); return 0; }
        if (strcmp(op, "-") == 0) { printf("%d\n", calc_sub(a, b)); return 0; }
        if (strcmp(op, "*") == 0 || strcmp(op, "x") == 0) {
            printf("%d\n", calc_mul(a, b)); return 0;
        }
        if (strcmp(op, "/") == 0) {
            int q = calc_div(a, b, &err);
            if (err) { printf("error: divide by zero\n"); return 1; }
            printf("%d\n", q);
            return 0;
        }
        if (strcmp(op, "gcd") == 0) { printf("%d\n", calc_gcd(a, b)); return 0; }
        if (strcmp(op, "pow") == 0) { printf("%d\n", calc_pow(a, b)); return 0; }
        printf("unknown op: %s (use +, -, *, /, gcd, pow)\n", op);
        return 1;
    }

    int err = 0;
    int r1 = calc_add(19, 23);
    int r2 = calc_mul(6, 7);
    int r3 = calc_div(84, 2, &err);
    int r4 = calc_gcd(1071, 462);
    int r5 = calc_pow(2, 10);
    if (r1 == 42 && r2 == 42 && r3 == 42 && !err && r4 == 21 && r5 == 1024) {
        printf("MULTIFILE_CALC_OK (42, 42, 42, gcd=21, 2^10=1024)\n");
        return 0;
    }
    printf("MULTIFILE_CALC_FAIL\n");
    return 1;
}

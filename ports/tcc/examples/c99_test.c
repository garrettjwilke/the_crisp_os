#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <stdarg.h>
#include <string.h>
#include <setjmp.h>

typedef struct {
    int a;
    short b;
    unsigned char c;
    struct {
        unsigned lo : 4;
        unsigned hi : 4;
    } bits;
} TestStruct;

static int sum_va(int n, ...) {
    va_list ap;
    int total = 0;
    int i;
    va_start(ap, n);
    for (i = 0; i < n; i++)
        total += va_arg(ap, int);
    va_end(ap);
    return total;
}

static int fib(int n) {
    if (n <= 1) return n;
    return fib(n - 1) + fib(n - 2);
}

static int sw_test(int x) {
    switch (x) {
    case 0: return 10;
    case 1: return 20;
    case 2: return 30;
    case 5: return 50;
    default: return -1;
    }
}

static jmp_buf jb;
static void do_jump(int val) {
    longjmp(jb, val);
}

int main(int argc, char **argv) {
    int fails = 0;

    /* 1. 32-bit arithmetic: mul, div, mod, shifts */
    int a = 12345, b = 67;
    if (a * b != 827115) { printf("FAIL mul: %d\n", a * b); fails++; }
    if (a / b != 184)    { printf("FAIL div: %d\n", a / b); fails++; }
    if (a % b != 17)     { printf("FAIL mod: %d\n", a % b); fails++; }
    if ((-a) / b != -184){ printf("FAIL sdiv: %d\n", (-a) / b); fails++; }
    if (((unsigned)0x80000000u >> 4) != 0x08000000u) {
        printf("FAIL ushr\n"); fails++;
    }

    /* 2. Recursion & switch */
    if (fib(10) != 55) { printf("FAIL fib: %d\n", fib(10)); fails++; }
    if (sw_test(2) != 30 || sw_test(5) != 50 || sw_test(9) != -1) {
        printf("FAIL switch\n"); fails++;
    }

    /* 3. Structs, pointers, bitfields */
    TestStruct ts;
    ts.a = -42;
    ts.b = 1000;
    ts.c = 250;
    ts.bits.lo = 0x5;
    ts.bits.hi = 0xA;
    TestStruct *p = &ts;
    if (p->a != -42 || p->b != 1000 || p->c != 250 ||
        p->bits.lo != 5 || p->bits.hi != 10) {
        printf("FAIL struct: %d %d %d %u %u\n",
               p->a, p->b, p->c, p->bits.lo, p->bits.hi);
        fails++;
    }

    /* 4. 64-bit long long */
    long long x = 1000000LL;
    long long y = 3000000LL;
    long long prod = x * y;
    if (prod != 3000000000000LL) {
        printf("FAIL ll mul\n"); fails++;
    }
    if ((prod / 1500000LL) != 2000000LL) {
        printf("FAIL ll div\n"); fails++;
    }

    /* 5. Soft-float double & float */
    double d1 = 3.5, d2 = 2.0;
    double d3 = (d1 + d2) * 4.0; /* 22.0 */
    if ((int)d3 != 22) { printf("FAIL double: %d\n", (int)d3); fails++; }
    float f1 = 1.5f, f2 = 6.0f;
    if ((int)(f1 * f2) != 9) { printf("FAIL float: %d\n", (int)(f1 * f2)); fails++; }

    /* 6. Varargs */
    int vs = sum_va(5, 10, 20, 30, 40, 50);
    if (vs != 150) { printf("FAIL varargs: %d\n", vs); fails++; }

    /* 7. setjmp / longjmp */
    volatile int jumped = 0;
    int jr = setjmp(jb);
    if (jr == 0) {
        do_jump(77);
    } else {
        jumped = jr;
    }
    if (jumped != 77) { printf("FAIL setjmp: %d\n", jumped); fails++; }

    /* 8. malloc / snprintf */
    char *buf = (char *)malloc(64);
    if (!buf) { printf("FAIL malloc\n"); fails++; }
    else {
        snprintf(buf, 64, "ok:%d", argc);
        if (strncmp(buf, "ok:", 3) != 0) { printf("FAIL snprintf\n"); fails++; }
        free(buf);
    }

    if (fails == 0) {
        printf("C99_TEST_PASS (all 8 suites ok)\n");
        return 0;
    }
    printf("C99_TEST_FAIL (%d failures)\n", fails);
    return 1;
}

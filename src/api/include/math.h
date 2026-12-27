/* the crisp OS — minimal <math.h> */
#ifndef _CRISP_MATH_H
#define _CRISP_MATH_H

#define HUGE_VAL  (__builtin_huge_val())
#define INFINITY  (__builtin_inff())
#define NAN       (__builtin_nanf(""))

double ldexp(double x, int exp);
long double ldexpl(long double x, int exp);
double fabs(double x);
double floor(double x);
double ceil(double x);

#endif

#ifndef _CRISP_ASSERT_H
#define _CRISP_ASSERT_H

#ifdef NDEBUG
#define assert(expr) ((void)0)
#else
#include <stdio.h>
#include <stdlib.h>
#define assert(expr) \
    ((expr) ? (void)0 : (fprintf(stderr, "assert failed: %s (%s:%d)\n", #expr, __FILE__, __LINE__), abort()))
#endif

#endif

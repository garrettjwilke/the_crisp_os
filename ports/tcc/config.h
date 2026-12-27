/* TinyCC configuration for the crisp OS (MC68000 + CRX1) */
#ifndef TCC_VERSION
# define TCC_VERSION "0.9.28rc"
#endif

#define TCC_TARGET_M68K 1
#define TCC_TARGET_CRISP 1

#define CONFIG_TCC_STATIC 1
#define CONFIG_TCC_BCHECK 0
#define CONFIG_TCC_BACKTRACE 0
#define CONFIG_TCC_SEMLOCK 0
#define CONFIG_TCC_PREDEFS 1
#define CONFIG_NEW_MACHO 0

#ifndef TCC_LIBTCC1
# define TCC_LIBTCC1 ""
#endif

#ifndef CONFIG_TCCDIR
# define CONFIG_TCCDIR "/apps/tcc"
#endif

#ifndef CONFIG_TCC_CRTPREFIX
# define CONFIG_TCC_CRTPREFIX "{B}/lib"
#endif

#ifndef CONFIG_TCC_SYSINCLUDEPATHS
# define CONFIG_TCC_SYSINCLUDEPATHS "{B}/include:/usr/include"
#endif

#ifndef CONFIG_TCC_LIBPATHS
# define CONFIG_TCC_LIBPATHS "{B}/lib:/usr/lib"
#endif

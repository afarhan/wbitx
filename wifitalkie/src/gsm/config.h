/*
 * config.h — libgsm's configuration, for the wifitalkie (ESP32-C3) and the
 * host tests, in place of the original's, which is for a Unix's tools.
 * Only what the coder itself uses: the C library's headers, and SASR, that
 * >> on a negative number is an arithmetic shift, as it is with GCC on both,
 * which spares the coder a slower reckoning of it in its inner loops.
 */
#ifndef	CONFIG_H
#define	CONFIG_H
#define	HAS_STDLIB_H	1
#define	HAS_LIMITS_H	1
#define	HAS_STRING_H	1
#define	SASR		1
#endif	/* CONFIG_H */

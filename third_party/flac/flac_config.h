/* decks4all: build settings for the vendored libFLAC (encoder and the decoder
 * parts it needs) instead of a generated config.h, so that it builds as plain
 * sources in the normal one-line compile. No Ogg, no threads, no x86 assembly;
 * NEON on 64 bit ARM. */
#ifndef D4A_FLAC_CONFIG_H
#define D4A_FLAC_CONFIG_H
#if !defined(__STDC_FORMAT_MACROS)
#define __STDC_FORMAT_MACROS
#endif
#define FLAC__NO_DLL 1
#define FLAC__HAS_OGG 0
#define HAVE_STDINT_H 1
#define HAVE_INTTYPES_H 1
#define HAVE_LROUND 1
#define HAVE_BSWAP16 1
#define HAVE_BSWAP32 1
#define PACKAGE_VERSION "1.5.0"
#if defined(__aarch64__) && defined(__ARM_NEON)
#define FLAC__CPU_ARM64 1
#define HAVE_ARM_NEON_H 1
#define FLAC__HAS_NEONINTRIN 1
#define FLAC__HAS_A64NEONINTRIN 1
#else
#define FLAC__NO_ASM 1
#endif
#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
#define CPU_IS_BIG_ENDIAN 1
#define WORDS_BIGENDIAN 1
#else
#define CPU_IS_BIG_ENDIAN 0
#endif
#endif

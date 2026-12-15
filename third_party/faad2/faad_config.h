/* decks4all: build settings for the vendored FAAD2, taken from FAAD2's own
 * CMakeLists.txt "predefined config" (floating point, no DRM, DRC on), so the
 * library builds as plain sources in the normal one-line compile. */
#ifndef FAAD_CONFIG_H
#define FAAD_CONFIG_H
#define HAVE_INTTYPES_H 1
#define HAVE_MEMCPY 1
#define HAVE_STRING_H 1
#define HAVE_STRINGS_H 1
#define HAVE_SYS_STAT_H 1
#define HAVE_SYS_TYPES_H 1
#define HAVE_LRINTF 1
#define APPLY_DRC 1
#define PACKAGE_VERSION "2.11.4"
#endif

#!/bin/sh
# Writes the configuration headers libjpeg-turbo's own build would generate.
set -e
src=$1; out=$2; mkdir -p "$out"
sed -e 's/@JPEG_LIB_VERSION@/62/;s/@VERSION@/2.1.5.1/;s/@LIBJPEG_TURBO_VERSION_NUMBER@/2001005/;s/@BITS_IN_JSAMPLE@/8/' \
    -e 's/#cmakedefine D_ARITH_CODING_SUPPORTED 1/#define D_ARITH_CODING_SUPPORTED 1/' \
    -e 's/#cmakedefine MEM_SRCDST_SUPPORTED 1/#define MEM_SRCDST_SUPPORTED 1/' \
    -e '/#cmakedefine/d' "$src/jconfig.h.in" > "$out/jconfig.h"
sed -e 's/@BUILD@/avatar-studio/;s/@INLINE@/__inline__ __attribute__((always_inline))/;s/@THREAD_LOCAL@//' \
    -e 's/@CMAKE_PROJECT_NAME@/libjpeg-turbo/;s/@VERSION@/2.1.5.1/;s/@SIZE_T@/8/' \
    -e 's/#cmakedefine HAVE_BUILTIN_CTZL/#define HAVE_BUILTIN_CTZL/;/#cmakedefine/d' "$src/jconfigint.h.in" > "$out/jconfigint.h"
sed -e 's/@COPYRIGHT_YEAR@/1991-2023/' "$src/jversion.h.in" > "$out/jversion.h"

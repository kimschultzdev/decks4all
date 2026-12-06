/* decks4all -- Copyright (C) 2026 Kim Schultz (@kimschultz.jpg, kimschultz.com.br)
 * SPDX-License-Identifier: GPL-3.0-or-later -- see LICENSE */
/* Single-header library implementations, kept in one translation unit so
 * their warnings stay out of the project's own code. */
#define DR_MP3_IMPLEMENTATION
#include "../third_party/dr_mp3.h"

#define DR_FLAC_IMPLEMENTATION
#include "../third_party/dr_flac.h"

#define DR_WAV_IMPLEMENTATION
#include "../third_party/dr_wav.h"

#define STB_TRUETYPE_IMPLEMENTATION
#include "../third_party/stb_truetype.h"

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "../third_party/stb_image_write.h"

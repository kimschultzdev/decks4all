/*
 * Copyright (c) 2011 Apple Inc. All rights reserved.
 * Licensed under the Apache License, Version 2.0 (see LICENSE in this folder).
 *
 * decks4all: C port of ALACDecoder.h/.cpp from macosforge/alac (commit
 * c38887c5c5e6). The class became a struct plus functions taking it as the
 * first argument; Init() reads the ALACSpecificConfig byte by byte (the
 * original casts the cookie to a struct and relies on EndianPortable, which
 * does not know ARM); Decode() refuses partial frames longer than frameLength
 * and stops when a damaged frame would read past the end of its buffer.
 */
#ifndef ALAC_DEC_H
#define ALAC_DEC_H
#include <stdint.h>
#include "ALACAudioTypes.h"
#include "ALACBitUtilities.h"

typedef struct ALACDecoder {
	ALACSpecificConfig	mConfig;
	uint16_t			mActiveElements;
	int32_t *			mMixBufferU;
	int32_t *			mMixBufferV;
	int32_t *			mPredictor;
	uint16_t *			mShiftBuffer;	/* shares mPredictor's memory */
} ALACDecoder;

ALACDecoder *ALACDecoderNew( void );
void         ALACDecoderFree( ALACDecoder * self );
/* the 'alac' box payload after its full-box header, or a cookie with 'frma'/'alac' atoms */
int32_t      ALACDecoderInit( ALACDecoder * self, const void * inMagicCookie, uint32_t inMagicCookieSize );
/* samples interleaved, bitDepth 16: int16, 20/24: packed 3 bytes, 32: int32 */
int32_t      ALACDecoderDecode( ALACDecoder * self, BitBuffer * bits, uint8_t * sampleBuffer, uint32_t numSamples, uint32_t numChannels, uint32_t * outNumSamples );
#endif

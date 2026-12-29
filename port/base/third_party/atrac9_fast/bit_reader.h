#pragma once

typedef struct {
	const unsigned char * Buffer;
	int Position;
} BitReaderCxt;

// Make MSVC compiler happy. Leave const in for value parameters

#include <string.h>

#include "utility.h"

void InitBitReaderCxt(BitReaderCxt* br, const void * buffer);
void AlignPosition(BitReaderCxt* br, const unsigned int multiple);

static inline unsigned long long BitsAt(const unsigned char* buffer, int position)
{
	unsigned long long word;
	memcpy(&word, buffer + (position >> 3), sizeof(word));
	return __builtin_bswap64(word) << (position & 7);
}

static inline int PeekInt(BitReaderCxt* br, const int bits)
{
	return (int)(BitsAt(br->Buffer, br->Position) >> 1 >> (63 - bits));
}

static inline int ReadInt(BitReaderCxt* br, const int bits)
{
	const int value = PeekInt(br, bits);
	br->Position += bits;
	return value;
}

static inline int ReadSignedInt(BitReaderCxt* br, const int bits)
{
	const int value = PeekInt(br, bits);
	br->Position += bits;
	return SignExtend32(value, bits);
}

static inline int ReadOffsetBinary(BitReaderCxt* br, const int bits)
{
	const int offset = 1 << (bits - 1);
	const int value = PeekInt(br, bits) - offset;
	br->Position += bits;
	return value;
}

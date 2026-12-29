#pragma once

#include "../atrac9/libatrac9.h"

void* Atrac9FastGetHandle(void);
void Atrac9FastReleaseHandle(void* handle);
int Atrac9FastInitDecoder(void* handle, unsigned char* config);
int Atrac9FastDecode(void* handle, const unsigned char* audio, short* pcm, int* bytesUsed);
int Atrac9FastGetCodecInfo(void* handle, Atrac9CodecInfo* info);
int Atrac9FastAddsNoise(void* handle);

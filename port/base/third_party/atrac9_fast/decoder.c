#include "names.h"
#include <arm_neon.h>
#include <stdint.h>
#include "decoder.h"
#include "bit_reader.h"
#include "imdct.h"
#include "quantization.h"
#include "tables.h"
#include "unpack.h"
#include "utility.h"
#include <string.h>

static At9Status DecodeFrame(Frame* frame, BitReaderCxt* br, FrameWork* work);
static void Interleave(const short (*channels)[MAX_FRAME_SAMPLES], int channelCount, int sampleCount, short* out);

enum { PAGE = 4096 };

At9Status Decode(Atrac9Handle* handle, const unsigned char* audio, unsigned char* pcm, int* bytesUsed)
{
	Frame* frame = &handle->Frame;
	FrameWork work;
	BitReaderCxt br;
	if (!frame->IndexInSuperframe) frame->SuperframeLeft = handle->Config.SuperframeBytes;
	if (((uintptr_t)audio & (PAGE - 1)) + (unsigned)frame->SuperframeLeft + READ_AHEAD > PAGE)
	{
		memcpy(work.Input, audio, (size_t)frame->SuperframeLeft);
		memset(work.Input + frame->SuperframeLeft, 0, READ_AHEAD);
		audio = work.Input;
	}
	InitBitReaderCxt(&br, audio);
	ERROR_CHECK(DecodeFrame(frame, &br, &work));
	Interleave((const short (*)[MAX_FRAME_SAMPLES])work.Pcm, handle->Config.ChannelCount, handle->Config.FrameSamples, (short*)pcm);
	*bytesUsed = br.Position / 8;
	frame->SuperframeLeft -= *bytesUsed;
	return ERR_SUCCESS;
}

static At9Status DecodeFrame(Frame* frame, BitReaderCxt* br, FrameWork* work)
{
	const int blockCount = frame->Config->ChannelConfig.BlockCount;
	for (int i = 0; i < frame->Config->ChannelCount; i++) frame->Channels[i]->Work = &work->Channels[i];
	ERROR_CHECK(UnpackFrame(frame, br));
	for (int i = 0, channel = 0; i < blockCount; i++)
	{
		Block* block = &frame->Blocks[i];
		MakeSpectra(block, work);
		for (int c = 0; c < block->ChannelCount; c++) RunImdct(&block->Channels[c].Mdct, work->Spectra[c], work->Pcm[channel++]);
	}
	return ERR_SUCCESS;
}

static void Interleave(const short (*channels)[MAX_FRAME_SAMPLES], int channelCount, int sampleCount, short* out)
{
	if (channelCount == 1)
	{
		memcpy(out, channels[0], sizeof(short) * (size_t)sampleCount);
		return;
	}
	for (int i = 0; channelCount == 2 && i < sampleCount; i += 8)
	{
		const int16x8x2_t both = {{vld1q_s16(channels[0] + i), vld1q_s16(channels[1] + i)}};
		vst2q_s16(out + 2 * i, both);
	}
	for (int i = 0; channelCount == 4 && i < sampleCount; i += 8)
	{
		const int16x8x4_t all = {{vld1q_s16(channels[0] + i), vld1q_s16(channels[1] + i), vld1q_s16(channels[2] + i), vld1q_s16(channels[3] + i)}};
		vst4q_s16(out + 4 * i, all);
	}
	for (int c = 0; channelCount > 4 && c < channelCount; c++)
		for (int i = 0; i < sampleCount; i++) out[channelCount * i + c] = channels[c][i];
}

int GetCodecInfo(Atrac9Handle* handle, CodecInfo * pCodecInfo)
{
	pCodecInfo->Channels = handle->Config.ChannelCount;
	pCodecInfo->ChannelConfigIndex = handle->Config.ChannelConfigIndex;
	pCodecInfo->SamplingRate = handle->Config.SampleRate;
	pCodecInfo->SuperframeSize = handle->Config.SuperframeBytes;
	pCodecInfo->FramesInSuperframe = handle->Config.FramesPerSuperframe;
	pCodecInfo->FrameSamples = handle->Config.FrameSamples;
	pCodecInfo->Wlength = handle->Wlength;
	memcpy(pCodecInfo->ConfigData, handle->Config.ConfigData, CONFIG_DATA_SIZE);
	return ERR_SUCCESS;
}

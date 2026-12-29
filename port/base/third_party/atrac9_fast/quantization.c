#include "names.h"
#include "quantization.h"
#include "band_extension.h"
#include "tables.h"
#include <string.h>

static float StepHigh[16], StepLow[16];
static double StepFine[32];

void InitQuantizerSteps(void)
{
	memcpy(StepFine, QuantizerFineStepSize, sizeof(QuantizerFineStepSize));
	for (int i = 0; i < 16; i++)
	{
		StepHigh[i] = (float)QuantizerStepSize[i];
		StepLow[i] = (float)(QuantizerStepSize[i] - StepHigh[i]);
	}
}

static double PreciseValue(const Channel* channel, int unit, int at)
{
	const int fine = channel->PrecisionsFine[unit] > 0 ? channel->Work->Fine[at] : 0;
	return channel->Work->Quantized[at] * QuantizerStepSize[channel->Precisions[unit]] + fine * StepFine[channel->PrecisionsFine[unit]];
}

static void MakeUnit(const Channel* channel, int unit, float* spectra)
{
	typedef float Lanes __attribute__((vector_size(16)));
	typedef float LanesAt __attribute__((vector_size(16), aligned(4), may_alias));
	typedef short Halves __attribute__((vector_size(8), aligned(2), may_alias));
	const int from = QuantUnitToCoeffIndex[unit], to = QuantUnitToCoeffIndex[unit + 1];
	const float scale = (float)SpectrumScale[channel->ScaleFactors[unit]];
	int k = from;
	if (channel->PrecisionsFine[unit] > 0)
	{
		for (; k < to; k++) spectra[k] = (float)(PreciseValue(channel, unit, k) * SpectrumScale[channel->ScaleFactors[unit]]);
		return;
	}
	const short* quantized = channel->Work->Quantized;
	const float high = StepHigh[channel->Precisions[unit]] * scale, low = StepLow[channel->Precisions[unit]] * scale;
	for (; k + 4 <= to; k += 4)
	{
		const Lanes q = __builtin_convertvector(*(const Halves*)(quantized + k), Lanes);
		*(LanesAt*)(spectra + k) = __builtin_elementwise_fma(q, (Lanes){high, high, high, high}, q * (Lanes){low, low, low, low});
	}
	for (; k < to; k++) spectra[k] = __builtin_fmaf(quantized[k], high, quantized[k] * low);
}

static void CopyStereo(const Block* block, float (*spectra)[MAX_FRAME_SAMPLES])
{
	const int source = block->PrimaryChannelIndex == 0 ? 0 : 1, dest = 1 - source;
	for (int i = block->StereoQuantizationUnit; i < block->QuantizationUnitCount; i++)
	{
		const double ratio = SpectrumScale[block->Channels[dest].ScaleFactors[i]] / SpectrumScale[block->Channels[source].ScaleFactors[i]];
		const float scale = (float)(block->JointStereoSigns[i] > 0 ? -ratio : ratio);
		for (int k = QuantUnitToCoeffIndex[i]; k < QuantUnitToCoeffIndex[i + 1]; k++) spectra[dest][k] = spectra[source][k] * scale;
	}
}

static void MakeExtended(Block* block, FrameWork* work)
{
	const int end = QuantUnitToCoeffIndex[block->QuantizationUnitCount];
	for (int c = 0; c < block->ChannelCount; c++)
	{
		Channel* channel = &block->Channels[c];
		channel->Spectra = work->Precise[c];
		for (int i = 0; i < channel->CodedQuantUnits; i++)
			for (int k = QuantUnitToCoeffIndex[i]; k < QuantUnitToCoeffIndex[i + 1]; k++) channel->Spectra[k] = PreciseValue(channel, i, k);
	}
	if (block->BlockType == Stereo)
	{
		const int source = block->PrimaryChannelIndex == 0 ? 0 : 1;
		for (int i = block->StereoQuantizationUnit; i < block->QuantizationUnitCount; i++)
			for (int k = QuantUnitToCoeffIndex[i]; k < QuantUnitToCoeffIndex[i + 1]; k++) work->Precise[1 - source][k] = block->JointStereoSigns[i] > 0 ? -work->Precise[source][k] : work->Precise[source][k];
	}
	for (int c = 0; c < block->ChannelCount; c++)
	{
		double* spectra = work->Precise[c];
		for (int i = 0; i < block->QuantizationUnitCount; i++)
			for (int k = QuantUnitToCoeffIndex[i]; k < QuantUnitToCoeffIndex[i + 1]; k++) spectra[k] *= SpectrumScale[block->Channels[c].ScaleFactors[i]];
		memset(spectra + end, 0, sizeof(double) * (MAX_FRAME_SAMPLES - end));
	}
	ApplyBandExtension(block);
	for (int c = 0; c < block->ChannelCount; c++)
		for (int k = 0; k < MAX_FRAME_SAMPLES; k++) work->Spectra[c][k] = (float)work->Precise[c][k];
}

void MakeSpectra(Block* block, FrameWork* work)
{
	if (block->BandExtensionEnabled && block->HasExtensionData)
	{
		MakeExtended(block, work);
		return;
	}
	const int end = QuantUnitToCoeffIndex[block->QuantizationUnitCount];
	for (int c = 0; c < block->ChannelCount; c++)
	{
		for (int i = 0; i < block->Channels[c].CodedQuantUnits; i++) MakeUnit(&block->Channels[c], i, work->Spectra[c]);
		memset(work->Spectra[c] + end, 0, sizeof(float) * (MAX_FRAME_SAMPLES - end));
	}
	if (block->BlockType == Stereo) CopyStereo(block, work->Spectra);
}

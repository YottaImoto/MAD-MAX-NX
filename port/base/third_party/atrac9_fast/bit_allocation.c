#include "names.h"
#include "bit_allocation.h"
#include "tables.h"
#include "utility.h"
#include <string.h>

static unsigned char GradientCurves[48][48];

At9Status CreateGradient(Block* block)
{
	int valueCount = block->GradientEndValue - block->GradientStartValue;
	int unitCount = block->GradientEndUnit - block->GradientStartUnit;

	for (int i = 0; i < block->GradientEndUnit; i++)
	{
		block->Gradient[i] = block->GradientStartValue;
	}

	for (int i = block->GradientEndUnit; i <= block->QuantizationUnitCount; i++)
	{
		block->Gradient[i] = block->GradientEndValue;
	}
	if (unitCount <= 0) return ERR_SUCCESS;
	if (valueCount == 0) return ERR_SUCCESS;

	const unsigned char* curve = GradientCurves[unitCount - 1];
	if (valueCount <= 0)
	{
		double scale = (-valueCount - 1) / 31.0;
		int baseVal = block->GradientStartValue - 1;
		for (int i = block->GradientStartUnit; i < block->GradientEndUnit; i++)
		{
			block->Gradient[i] = baseVal - (int)(curve[i - block->GradientStartUnit] * scale);
		}
	}
	else
	{
		double scale = (valueCount - 1) / 31.0;
		int baseVal = block->GradientStartValue + 1;
		for (int i = block->GradientStartUnit; i < block->GradientEndUnit; i++)
		{
			block->Gradient[i] = baseVal + (int)(curve[i - block->GradientStartUnit] * scale);
		}
	}

	return ERR_SUCCESS;
}

void CalculateMask(Channel* channel)
{
	const int count = channel->Block->QuantizationUnitCount;
	int rises[MAX_QUANT_UNITS + 1] = {0}, falls[MAX_QUANT_UNITS + 1] = {0};
	for (int i = 1; i < count; i++)
	{
		const int delta = channel->ScaleFactors[i] - channel->ScaleFactors[i - 1];
		rises[i] = Min(Max(delta - 1, 0), 5);
		falls[i] = Min(Max(-delta - 1, 0), 5);
	}
	for (int i = 0; i < count; i++) channel->PrecisionMask[i] = rises[i] + falls[i + 1];
}

void CalculatePrecisions(Channel* channel)
{
	static const struct { int Mask, Factor, Shift; } modes[4] = {{0, 1, 0}, {-1, 1, 1}, {-1, 3, 3}, {-1, 1, 2}};
	const Block* block = channel->Block;
	const int mask = modes[block->GradientMode].Mask, factor = modes[block->GradientMode].Factor, shift = modes[block->GradientMode].Shift;
	for (int i = 0; i < block->QuantizationUnitCount; i++)
	{
		const int wanted = ((channel->ScaleFactors[i] + (channel->PrecisionMask[i] & mask) - block->Gradient[i]) * factor) >> shift;
		const int precision = Max(wanted, 1) + (i < block->GradientBoundary);
		channel->Precisions[i] = Min(precision, 15);
		channel->PrecisionsFine[i] = Max(precision - 15, 0);
	}
}

static const unsigned char BaseCurve[48] =
{
	1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 4, 4, 5, 5, 6, 7, 8, 9, 10, 11, 12, 13,
	15, 16, 18, 19, 20, 21, 22, 23, 24, 25, 26, 26, 27, 27, 28, 28, 28, 29, 29,
	29, 29, 30, 30, 30, 30
};

void GenerateGradientCurves()
{
	const int baseLength = sizeof(BaseCurve) / sizeof(BaseCurve[0]);	

	for (int length = 1; length <= baseLength; length++)
	{
		for (int i = 0; i < length; i++)
		{
			GradientCurves[length - 1][i] = BaseCurve[i * baseLength / length];
		}
	}
}

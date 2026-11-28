#pragma once
#include "Core/Types.h"
#include "Core/EngineString.h"
#include "Containers/Array.h"

#include <cassert>

enum class EHeightmapByteOrder : uint8
{
	LittleEndian,
	BigEndian
};

struct FHeightmapData
{
	bool IsValid() const
	{
		return Width >= 2 && Height >= 2 &&
		       static_cast<uint64>(Width) * Height == static_cast<uint64>(Samples.Num());
	}

	uint16 GetSample(uint32 Column, uint32 Row) const
	{
		assert(IsValid() && Column < Width && Row < Height);
		return Samples[Row * Width + Column];
	}

	// Integer sample lookup normalized to [0, 1]; no world scaling or interpolation.
	float GetNormalizedHeight(uint32 Column, uint32 Row) const
	{
		return static_cast<float>(GetSample(Column, Row)) / 65535.0f;
	}

	uint32 Width = 0;
	uint32 Height = 0;
	TArray<uint16> Samples;
};

struct FHeightmapImportSettings
{
	// RAW is headerless, unsigned 16-bit, single-channel data.
	uint32 RawWidth = 0;
	uint32 RawHeight = 0;
	EHeightmapByteOrder RawByteOrder = EHeightmapByteOrder::LittleEndian;
	// Reverse the row order after decoding either format.
	bool bFlipRows = false;
};

class FHeightmapLoader
{
	FHeightmapLoader() = delete;

public:
	// On failure, OutData is unchanged and OutError describes the cause.
	// On success, OutData is replaced and OutError is cleared.
	static bool Load(const FString& Path, const FHeightmapImportSettings& Settings,
	                 FHeightmapData& OutData, FString& OutError);

private:
	static bool LoadPNG16(const FString& Path, FHeightmapData& OutData, FString& OutError);
	static bool LoadRAW16(const FString& Path, const FHeightmapImportSettings& Settings,
	                      FHeightmapData& OutData, FString& OutError);
};

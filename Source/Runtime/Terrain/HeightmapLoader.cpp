#include "EnginePCH.h"
#include "HeightmapLoader.h"

#include "Asset/AssetUtils.h"
#include "Core/Misc/Paths.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <fstream>
#include <limits>
#include <memory>

// The implementation is already provided by Render/ImageLoader.cpp.
#include "stb_image.h"

namespace
{
	bool ValidateDimensions(uint32 Width, uint32 Height, FString& OutError)
	{
		if (Width < 2 || Height < 2)
		{
			OutError = "Heightmaps must contain at least 2 x 2 samples.";
			return false;
		}

		// TArray::SetNum and stb use signed 32-bit counts. Check before narrowing.
		const uint64 SampleCount = static_cast<uint64>(Width) * Height;
		if (SampleCount > static_cast<uint64>(std::numeric_limits<int32>::max()) / sizeof(uint16))
		{
			OutError = "Heightmap sample data exceeds the supported byte count.";
			return false;
		}
		return true;
	}

	bool ReadFileBytes(const FString& Path, uint64 ExpectedBytes,
	                   TArray<uint8>& OutBytes, FString& OutError)
	{
		std::ifstream File(FPaths::FromUtf8(Path), std::ios::binary | std::ios::ate);
		if (!File)
		{
			OutError = "Cannot open heightmap file: " + Path;
			return false;
		}

		const std::streamoff FileSize = File.tellg();
		if (FileSize <= 0)
		{
			OutError = "Heightmap file is empty or its size could not be read: " + Path;
			return false;
		}
		if (ExpectedBytes != 0 && static_cast<uint64>(FileSize) != ExpectedBytes)
		{
			OutError = "RAW file size does not match Width * Height * 2: " + Path;
			return false;
		}
		if (static_cast<uint64>(FileSize) > static_cast<uint64>(std::numeric_limits<int32>::max()))
		{
			OutError = "Heightmap file exceeds the supported byte count: " + Path;
			return false;
		}

		OutBytes.SetNum(static_cast<int32>(FileSize));
		File.seekg(0, std::ios::beg);
		if (!File.read(reinterpret_cast<char*>(OutBytes.GetData()), static_cast<std::streamsize>(FileSize)))
		{
			OutError = "Could not read the complete heightmap file: " + Path;
			return false;
		}
		return true;
	}

	void FlipRows(FHeightmapData& Data)
	{
		for (uint32 Row = 0; Row < Data.Height / 2; ++Row)
		{
			uint16* Top = Data.Samples.GetData() + static_cast<size_t>(Row) * Data.Width;
			uint16* Bottom = Data.Samples.GetData() + static_cast<size_t>(Data.Height - 1 - Row) * Data.Width;
			std::swap_ranges(Top, Top + Data.Width, Bottom);
		}
	}
}

bool FHeightmapLoader::Load(const FString& Path, const FHeightmapImportSettings& Settings,
                           FHeightmapData& OutData, FString& OutError)
{
	OutError.clear();
	if (Path.empty())
	{
		OutError = "Heightmap path is empty.";
		return false;
	}

	const FString ResolvedPath = FAssetUtils::ResolveAssetFilePath(Path);
	if (ResolvedPath.empty())
	{
		OutError = "Could not resolve heightmap path: " + Path;
		return false;
	}

	FString Extension = FPaths::ToUtf8(FPaths::FromUtf8(ResolvedPath).extension());
	std::transform(Extension.begin(), Extension.end(), Extension.begin(),
	               [](unsigned char Character) { return static_cast<char>(std::tolower(Character)); });

	// Commit only after decoding and validation have both succeeded.
	FHeightmapData LoadedData;
	if (Extension == ".png")
	{
		if (!LoadPNG16(ResolvedPath, LoadedData, OutError))
			return false;
	}
	else if (Extension == ".raw")
	{
		if (!LoadRAW16(ResolvedPath, Settings, LoadedData, OutError))
			return false;
	}
	else
	{
		OutError = "Unsupported heightmap extension; expected .png or .raw: " + Path;
		return false;
	}

	if (!LoadedData.IsValid())
	{
		OutError = "Decoded heightmap has invalid dimensions or sample count: " + Path;
		return false;
	}
	if (Settings.bFlipRows)
		FlipRows(LoadedData);

	OutData = std::move(LoadedData);
	return true;
}

bool FHeightmapLoader::LoadPNG16(const FString& Path, FHeightmapData& OutData, FString& OutError)
{
	TArray<uint8> FileBytes;
	if (!ReadFileBytes(Path, 0, FileBytes, OutError))
		return false;

	// stb auto-detects formats, so verify that a .png really contains PNG data.
	constexpr uint8 PNGSignature[] = {137, 80, 78, 71, 13, 10, 26, 10};
	if (FileBytes.Num() < static_cast<int32>(sizeof(PNGSignature)) ||
	    std::memcmp(FileBytes.GetData(), PNGSignature, sizeof(PNGSignature)) != 0)
	{
		OutError = "Heightmap file does not have a PNG signature: " + Path;
		return false;
	}

	int Width = 0, Height = 0, Channels = 0;
	if (!stbi_info_from_memory(FileBytes.GetData(), FileBytes.Num(), &Width, &Height, &Channels))
	{
		OutError = "Could not read PNG header: " + Path;
		return false;
	}
	if (!stbi_is_16_bit_from_memory(FileBytes.GetData(), FileBytes.Num()) || Channels != 1)
	{
		OutError = "Heightmap PNG must be 16-bit grayscale with one channel: " + Path;
		return false;
	}
	if (Width < 2 || Height < 2 || !ValidateDimensions(static_cast<uint32>(Width), static_cast<uint32>(Height), OutError))
	{
		if (OutError.empty())
			OutError = "Heightmaps must contain at least 2 x 2 samples.";
		return false;
	}

	// Follow ImageLoader's unflipped stb convention; apply bFlipRows ourselves.
	// Do not modify stb's shared flip setting here.
	const int ExpectedWidth = Width;
	const int ExpectedHeight = Height;
	using FStbiPixels = std::unique_ptr<stbi_us, decltype(&stbi_image_free)>;
	FStbiPixels Pixels(stbi_load_16_from_memory(FileBytes.GetData(), FileBytes.Num(),
	                                          &Width, &Height, &Channels, 1),
	                   &stbi_image_free); 
	if (!Pixels)
	{
		const char* Reason = stbi_failure_reason();
		OutError = "Could not decode heightmap PNG: " + Path + " (" + (Reason ? Reason : "unknown error") + ")";
		return false;
	}
	if (Width != ExpectedWidth || Height != ExpectedHeight || Channels != 1)
	{
		OutError = "Decoded PNG does not match the validated header: " + Path;
		return false;
	}

	const int32 SampleCount = static_cast<int32>(static_cast<uint64>(Width) * Height);
	OutData.Samples.SetNum(SampleCount);
	std::memcpy(OutData.Samples.GetData(), Pixels.get(), static_cast<size_t>(SampleCount) * sizeof(uint16));
	OutData.Width = static_cast<uint32>(Width);
	OutData.Height = static_cast<uint32>(Height);
	return true;
}

bool FHeightmapLoader::LoadRAW16(const FString& Path, const FHeightmapImportSettings& Settings,
                               FHeightmapData& OutData, FString& OutError)
{
	if (!ValidateDimensions(Settings.RawWidth, Settings.RawHeight, OutError))
		return false;
	if (Settings.RawByteOrder != EHeightmapByteOrder::LittleEndian &&
	    Settings.RawByteOrder != EHeightmapByteOrder::BigEndian)
	{
		OutError = "Invalid RAW byte order.";
		return false;
	}

	const uint64 SampleCount = static_cast<uint64>(Settings.RawWidth) * Settings.RawHeight;
	TArray<uint8> FileBytes;
	if (!ReadFileBytes(Path, SampleCount * sizeof(uint16), FileBytes, OutError))
		return false;

	OutData.Samples.SetNum(static_cast<int32>(SampleCount));
	const bool bLittleEndian = Settings.RawByteOrder == EHeightmapByteOrder::LittleEndian;
	for (int32 Index = 0; Index < OutData.Samples.Num(); ++Index)
	{
		const uint16 First = FileBytes[static_cast<uint32>(Index) * 2];
		const uint16 Second = FileBytes[static_cast<uint32>(Index) * 2 + 1];
		OutData.Samples[Index] = bLittleEndian ? static_cast<uint16>(First | (Second << 8))
		                                      : static_cast<uint16>((First << 8) | Second);
	}
	OutData.Width = Settings.RawWidth;
	OutData.Height = Settings.RawHeight;
	return true;
}

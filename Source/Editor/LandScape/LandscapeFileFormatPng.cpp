#include "EnginePCH.h"
#include "LandscapeFileFormatPng.h"
#include "stb_image.h"
#include "Core/Misc/Paths.h"
#include <format>

FLandscapeImportData<uint16> FLandscapeHeightFileFormat_Png::Import(const TCHAR* FileName, FLandscapeFileResolution ExpectedResolution) const
{
	FLandscapeImportData<uint16> result;

	int width, height, channels;
	const FString Utf8Path = FPaths::ToUtf8(std::filesystem::path(FileName));
	// 8bit PNG도 0~65535 범위로 늘려서(v * 257) 읽는다. 감마 변환은 하지 않는다.
	stbi_us* data = stbi_load_16(Utf8Path.c_str(), &width, &height, &channels, 1);

	if (data == nullptr)
	{
		result.ResultCode = ELandscapeImportResult::Error;
		result.ErrorMessage = "Error reading heightmap file";
		return result;
	}

	// 파일을 고를 때 확인한 해상도와 지금 실제로 읽은 크기가 다르면 쓰지 않는다.
	// (그 사이 파일이 바뀌었거나, UI에서 다른 해상도가 골라진 경우)
	if (static_cast<uint32>(width) != ExpectedResolution.Width || static_cast<uint32>(height) != ExpectedResolution.Height)
	{
		stbi_image_free(data);
		result.ResultCode = ELandscapeImportResult::Error;
		result.ErrorMessage = std::format("The heightmap file's resolution ({}x{}) does not match the requested resolution ({}x{})",
		                                  width, height, ExpectedResolution.Width, ExpectedResolution.Height);
		return result;
	}

	result.Data.SetNum(width * height);

	for (int y = 0; y < height; ++y)
	{
		for (int x = 0; x < width; ++x)
		{
			const int idx = y * width + x;
			result.Data[idx] = data[idx];
		}
	}

	stbi_image_free(data);
	return result;
}

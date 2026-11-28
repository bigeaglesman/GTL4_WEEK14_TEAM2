#include "EnginePCH.h"
#include "LandscapeFileFormatPng.h"
#include "stb_image.h"
#include "Core/Misc/Paths.h"

FLandscapeImportData<uint16> FLandscapeHeightFileFormat_Png::Import(const TCHAR* FileName) const
{
	FLandscapeImportData<uint16> result;

	int width, height, channels;
	const FString Utf8Path = FPaths::ToUtf8(std::filesystem::path(FileName));
	stbi_us* data = stbi_load_16(Utf8Path.c_str(), &width, &height, &channels, 1);

if (data != nullptr)
	{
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
	}
	return result;
}

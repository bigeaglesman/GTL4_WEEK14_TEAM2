#include "EnginePCH.h"
#include "LandscapeFileFormatRaw.h"

#include <filesystem>
#include <format>
#include <fstream>

FLandscapeImportData<uint16> FLandscapeHeightmapFileFormat_Raw::Import(const TCHAR* FileName, FLandscapeFileResolution ExpectedResolution) const
{
	FLandscapeImportData<uint16> Result;

	// RAW는 헤더가 없다. 16bit little-endian 높이값이 Width x Height개 나열되어 있을 뿐이다.
	// wide 경로로 열어서 한글 경로도 그대로 열린다.
	const std::filesystem::path Path(FileName);
	std::ifstream File(Path, std::ios::binary | std::ios::ate);
	if (!File)
	{
		Result.ResultCode = ELandscapeImportResult::Error;
		Result.ErrorMessage = "Error reading heightmap file";
		return Result;
	}

	// 해상도를 파일에서 알 수 없으므로, 고른 해상도로 파일 크기가 정확히 맞는지 확인한다.
	const uint64 FileSize = static_cast<uint64>(File.tellg());
	const uint64 PixelCount = static_cast<uint64>(ExpectedResolution.Width) * ExpectedResolution.Height;
	if (PixelCount == 0 || FileSize != PixelCount * sizeof(uint16))
	{
		Result.ResultCode = ELandscapeImportResult::Error;
		Result.ErrorMessage = std::format("The heightmap file's size ({} bytes) does not match the requested resolution ({}x{})",
		                                  FileSize, ExpectedResolution.Width, ExpectedResolution.Height);
		return Result;
	}

	Result.Data.SetNum(static_cast<int32>(PixelCount));
	File.seekg(0, std::ios::beg);
	// x86/x64는 little-endian이라 파일 바이트를 그대로 uint16 배열로 읽는다.
	File.read(reinterpret_cast<char*>(Result.Data.GetData()), static_cast<std::streamsize>(FileSize));
	if (!File)
	{
		Result.Data.Empty();
		Result.ResultCode = ELandscapeImportResult::Error;
		Result.ErrorMessage = "Error reading heightmap file";
		return Result;
	}

	return Result;
}

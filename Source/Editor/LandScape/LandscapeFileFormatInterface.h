#pragma once
#include "EnginePCH.h"


enum class ELandscapeImportResult : uint8
{
	Success = 0,
	Warning,
	Error,
};

template<class T>
struct FLandscapeImportData
{
	ELandscapeImportResult ResultCode = ELandscapeImportResult::Success;
	FString ErrorMessage;

	//데이터를 배열에 보관. 성공하면 Num() == ExpectedResolution.Width * Height가 보장된다.
	TArray<T> Data;
};

// 파일 포맷 경계에서만 쓰는 값 타입이라 리플렉션(USTRUCT)이 필요 없다.
struct FLandscapeFileResolution
{
	FLandscapeFileResolution() = default;
	FLandscapeFileResolution(uint32 InWidth, uint32 InHeight) : Width(InWidth), Height(InHeight) {}

	uint32 Width = 0;

	uint32 Height = 0;
};

template <class T>
class ILandscapeFileFormat
{
public:
	virtual ~ILandscapeFileFormat() = default;

	// ExpectedResolution: 파일을 고를 때 확인한 해상도. 실제로 읽은 크기가 다르면 Error를 돌려준다.
	virtual FLandscapeImportData<T> Import(const TCHAR* FileName, FLandscapeFileResolution ExpectedResolution) const = 0;
};

using ILandscapeHeightmapFileFormat = ILandscapeFileFormat<uint16>;
using ILandscapeWeightmapFileFormat = ILandscapeFileFormat<uint8>;
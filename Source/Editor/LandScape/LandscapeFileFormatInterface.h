#pragma once
#include "EnginePCH.h"


template<class T>
struct FLandscapeImportData
{
	//데이터를 배열에 보관
	TArray<T> Data;


};

UENUM()
enum class ELandscapeImportResult : uint8
{
	Success = 0,
	Warning,
	Error,
};

USTRUCT()
struct FLandscapeFileResolution
{
	//TODO : USTRUCT도 만들어야함
	//GENERATED_USTRUCT_BODY()

	FLandscapeFileResolution() {}
	FLandscapeFileResolution(uint32 InWidth, uint32 InHeight) : Width(InWidth), Height(InHeight) {}

	//UPROPERTY()
	uint32 Width = 0;

	//UPROPERTY()
	uint32 Height = 0;
};

template <class T>
class ILandscapeFileFormat
{
	virtual FLandscapeImportData<T> Import(const TCHAR* FileName) const = 0;
};

using ILandscapeHeightmapFileFormat = ILandscapeFileFormat<uint16>;
using ILandscapeWeightmapFileFormat = ILandscapeFileFormat<uint8>;
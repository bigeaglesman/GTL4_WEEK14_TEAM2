#pragma once

#include "Core/EngineString.h"

struct FLandscapeImportSettings;
struct FLandscapeSampleData;

// GPU 텍스처를 만들 수 있는 메인 스레드에서 호출한다.
class FLandscapeSampleLoader
{
public:
	// SplatMap 미지정 시 높이만 로드한다. 전체 성공 시에만 OutData를 교체한다.
	// 실패한 임시 텍스처도 에셋 매니저가 관리한다.
	static bool Load(const FLandscapeImportSettings& Settings, FLandscapeSampleData& OutData, FString& OutError);

private:
	static bool ValidateInputFiles(const FLandscapeImportSettings& Settings, FString& OutError);
	static bool LoadHeightmap(const FLandscapeImportSettings& Settings, FLandscapeSampleData& OutData, FString& OutError);
	static bool LoadSurfaceTextures(const FLandscapeImportSettings& Settings, FLandscapeSampleData& OutData, FString& OutError);
};

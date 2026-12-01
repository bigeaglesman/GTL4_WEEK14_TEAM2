#pragma once

#include "Core/EngineString.h"

// 배열 순서가 SplatMap의 R, G, B, A 채널과 일치한다. A도 투명도가 아닌 재질 가중치다.
struct FLandscapeLayerSource
{
	FString Name;
	FString AlbedoPath;
	FString NormalPath;
	bool bFlipNormalY = false;

	bool HasRequiredPaths() const { return !AlbedoPath.empty() && !NormalPath.empty(); }
};

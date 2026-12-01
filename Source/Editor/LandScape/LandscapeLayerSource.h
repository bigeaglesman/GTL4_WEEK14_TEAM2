#pragma once

#include "Core/EngineString.h"

class UMaterial;

// 배열 순서가 SplatMap의 R, G, B, A 채널과 일치한다. A도 투명도가 아닌 재질 가중치다.
struct FLandscapeLayerSource
{
	FString Name;
	// 미지정이면 엔진 기본 머티리얼을 사용한다.
	UMaterial* Material = nullptr;
};

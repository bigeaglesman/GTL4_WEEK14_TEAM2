#pragma once

#include "Containers/Array.h"
#include "Math/Vector4.h"

class UTexture2D;

// 전체 높이 배열은 이 값 타입이 소유한다. 텍스처는 UAssetManager가 관리하므로 참조만 한다.
// albedo는 sRGB 색상 데이터, SplatMap과 normal은 선형 데이터로 해석해야 한다.
struct FLandscapeSampleData
{
	static constexpr int32 LayerCount = 4;

	int32 ResolutionX = 0;
	int32 ResolutionY = 0;
	TArray<uint16> Heights;
	UTexture2D* SplatMap = nullptr;
	UTexture2D* Albedos[LayerCount] = {};
	UTexture2D* Normals[LayerCount] = {};
	bool FlipNormalY[LayerCount] = {};
	FVector4 LayerBaseColors[LayerCount] = {FVector4(1.0f), FVector4(1.0f), FVector4(1.0f), FVector4(1.0f)};

	// 스플랫 맵이 없으면 높이 데이터만 검증하며 단일/기본 머티리얼을 사용한다.
	bool HasSplatMap() const { return SplatMap != nullptr; }
	bool IsValid() const;
	void Reset();
};

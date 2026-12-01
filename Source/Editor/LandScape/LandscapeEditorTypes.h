#pragma once

#include "Core/EngineString.h"
#include "Math/Rotator.h"
#include "Math/Vector.h"
#include "Math/Vector2.h"
#include "Editor/LandScape/LandscapeLayerSource.h"
#include "Landscape/LandscapeSampleData.h"

class UMaterial;

// 새 랜드스케이프 생성/임포트 설정.
// FEdModeLandscape가 소유하고, FLandScapePanel은 참조로 읽고 쓴다.
struct FLandscapeImportSettings
{
	FString HeightmapFilePath;
	int32 HeightmapWidth = 2048;
	int32 HeightmapHeight = 2048;
	FString SplatMapFilePath;
	FLandscapeLayerSource Layers[FLandscapeSampleData::LayerCount] = {
		{"Grass"}, {"Dirt"}, {"Rock"}, {"Sand"}};
	UMaterial* Material = nullptr;
	FVector2 TileWorldSize = FVector2(1000.0f, 1000.0f);
	FVector2 TilingOffset;

	FVector Location = FVector(0.0f, 0.0f, 0.0f);
	FRotator Rotation = FRotator(0.0f, 0.0f, 0.0f);
	FVector Scale = FVector(100.0f, 100.0f, 100.0f);

	// 2의 거듭제곱이어야 LOD가 정점을 2^LOD 간격으로 건너뛸 때 경계에 정확히 떨어진다 (FLandscapeSharedBuffers)
	int32 SectionSizeQuads = 64;
	int32 SectionsPerComponent = 1;
	int32 ComponentCountX = 8;
	int32 ComponentCountY = 8;

	bool HasSplatMap() const { return !SplatMapFilePath.empty(); }

	int32 GetOverallResolutionX() const
	{
		return SectionSizeQuads * SectionsPerComponent * ComponentCountX + 1;
	}

	int32 GetOverallResolutionY() const
	{
		return SectionSizeQuads * SectionsPerComponent * ComponentCountY + 1;
	}

	int32 GetTotalComponents() const
	{
		return ComponentCountX * ComponentCountY;
	}
};

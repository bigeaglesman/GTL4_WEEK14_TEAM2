#include "EnginePCH.h"
#include "LandscapeActor.h"
#include "Components/LandscapeComponent.h"
#include "Landscape/LandscapeMaterialResources.h"
#include "Render/Material.h"

ALandscape::ALandscape() 
{
	SetRootComponent(CreateDefaultSubobject<USceneComponent>("LandscapeRoot"));
}

bool ALandscape::ImportSampleData(FLandscapeSampleData&& Data, int32 SectionSizeQuads, int32 SectionsPerComponent,
                                 int32 InCountX, int32 InCountY)
{
	if (!LandscapeComponents.IsEmpty() || !Data.IsValid() || SectionSizeQuads < 1 || SectionSizeQuads > 255 ||
	    SectionsPerComponent < 1 || SectionsPerComponent > 2 || InCountX < 1 || InCountX > 64 || InCountY < 1 || InCountY > 64)
	{
		return false;
	}
	const int32 Quads = SectionSizeQuads * SectionsPerComponent;
	if (Data.ResolutionX != Quads * InCountX + 1 || Data.ResolutionY != Quads * InCountY + 1)
	{
		return false;
	}
	if (Data.HasSplatMap() && LandscapeMaterial &&
	    (LandscapeMaterial->MaterialDomain != EMaterialDomain::Surface ||
	     LandscapeMaterial->BlendMode != EMaterialBlendMode::Opaque))
		return false;
	TSharedPtr<const FLandscapeMaterialResources> Resources;
	if (Data.HasSplatMap())
	{
		auto LayerResources = MakeShared<FLandscapeMaterialResources>();
		if (!LayerResources->Initialize(Data))
		{
			KRS_LOG(Error, "Landscape 4레이어 재질 리소스 생성 실패");
			return false;
		}
		Resources = std::move(LayerResources);
	}
	LandscapeResources = std::move(Resources);
	SampleData = std::move(Data);
	Import(SampleData.Heights, SectionSizeQuads, SectionsPerComponent, InCountX, InCountY);
	return true;
}

void ALandscape::SetLandscapeMaterial(UMaterial* InMaterial)
{
	if (LandscapeResources && InMaterial &&
	    (InMaterial->MaterialDomain != EMaterialDomain::Surface || InMaterial->BlendMode != EMaterialBlendMode::Opaque))
	{
		KRS_LOG(Warning, "4레이어 지형에는 Surface/Opaque 머티리얼을 지정해야 합니다.");
		return;
	}
	LandscapeMaterial = InMaterial;
	for (ULandscapeComponent* Component : LandscapeComponents)
	{
		Component->SetLandscapeMaterial(InMaterial);
	}
}

bool ALandscape::SetUVSettings(const FVector2& InTileWorldSize, const FVector2& InTilingOffset)
{
	if (!FLandscapeUVParams::AreTilingSettingsValid(InTileWorldSize, InTilingOffset))
		return false;
	for (ULandscapeComponent* Component : LandscapeComponents)
	{
		if (!Component->SetUVSettings(InTileWorldSize, InTilingOffset))
		{
			for (ULandscapeComponent* Previous : LandscapeComponents)
				Previous->SetUVSettings(TileWorldSize, TilingOffset);
			return false;
		}
	}
	TileWorldSize = InTileWorldSize;
	TilingOffset = InTilingOffset;
	return true;
}

void ALandscape::Import(const TArray<uint16>& Heights, int32 SectionSizeQuads, int32 SectionsPerComponent,
                        int32 InCountX, int32 InCountY)
{
	ComponentSizeQuads = SectionSizeQuads * SectionsPerComponent;
	ComponentCountX = InCountX;
	ComponentCountY = InCountY;

	const int32 Q = ComponentSizeQuads;
	const int32 ResX = Q * ComponentCountX + 1; // 전체 격자 열 수
	const int32 ResY = Q * ComponentCountY + 1; // 전체 격자 행 수

	for (int32 cy = 0; cy < ComponentCountY; ++cy)
	{
		for (int32 cx = 0; cx < ComponentCountX; ++cx)
		{
			auto* Comp = Cast<ULandscapeComponent>(AddComponent(ULandscapeComponent::StaticClass(), NAME_None));
			Comp->SetRelativeLocation(FVector(float(cx * Q), float(cy * Q), 0.0f));
			Comp->SetUVSettings(TileWorldSize, TilingOffset);
			Comp->SetLandscapeResources(LandscapeResources);

			// 자기 영역 복사와 메시 생성은 컴포넌트가 한다. 경계 노멀에 이웃 높이가 필요해서 전체 배열을 넘긴다.
			Comp->InitHeights(cx * Q, cy * Q, Q, Heights, ResX, ResY);
			Comp->SetLandscapeMaterial(LandscapeMaterial);
			LandscapeComponents.Add(Comp);
		}
	}
}

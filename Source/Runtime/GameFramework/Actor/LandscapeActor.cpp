#include "EnginePCH.h"
#include "LandscapeActor.h"
#include "Components/LandscapeComponent.h"
#include "Landscape/LandscapeMaterialResources.h"
#include "Render/Material.h"
#include "Serialization/MathSerialization.h"

#include <algorithm>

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

void ALandscape::PostEditChangeProperty(const FProperty& Property)
{
	// 프록시는 UpdateRenderState에서 이 값을 복사해 두므로, 바뀌면 다시 읽게 한다
	if (Property.Name == "LOD0ScreenSize")
	{
		for (ULandscapeComponent* Comp : LandscapeComponents)
		{
			if (Comp)
				Comp->MarkRenderStateDirty();
		}
	}
	Super::PostEditChangeProperty(Property);
}

void ALandscape::Serialize(FStructuredArchive::FRecord Record)
{
	// 부모가 Components 배열을 돌며 ULandscapeComponent를 만들고 각자의 높이까지 읽는다
	Super::Serialize(Record);

	// 텍스처 UV 타일 크기. FVector2는 UPROPERTY가 없어 직접 쓴다. 이 필드가 없는 이전 씬은 기본값(1000)을 쓴다
	if (TOptional<FStructuredArchive::FSlot> Slot = Record.TryEnterField("TileWorldSize", true))
		Slot.GetValue() << TileWorldSize;
	if (TOptional<FStructuredArchive::FSlot> Slot = Record.TryEnterField("TilingOffset", true))
		Slot.GetValue() << TilingOffset;

	// 복제(PPF_Duplicate)는 이 시점에 컴포넌트가 아직 안 읽혔을 수 있으므로 PostDuplicate에서 한다
	FArchive& Ar = Record.GetUnderlyingArchive();
	if (Ar.IsLoading() && !Ar.HasAnyPortFlags(EPropertyPortFlags::PPF_Duplicate))
		RebuildFromComponents();
}

void ALandscape::PostDuplicate(bool bDuplicateForPIE)
{
	Super::PostDuplicate(bDuplicateForPIE);
	RebuildFromComponents();
}

void ALandscape::RebuildFromComponents()
{
	LandscapeComponents.Reset();
	for (UActorComponent* Component : GetComponents())
	{
		if (ULandscapeComponent* Comp = Cast<ULandscapeComponent>(Component))
			LandscapeComponents.Add(Comp);
	}
	if (LandscapeComponents.IsEmpty())
		return;

	// 전체 격자 크기는 컴포넌트 배치에서 다시 구한다. 저장된 개수(ComponentCountX/Y)가 없는 씬도 읽을 수 있다
	int32 Q = ComponentSizeQuads > 0 ? ComponentSizeQuads : LandscapeComponents[0]->GetComponentSizeQuads();
	if (Q <= 0)
		return;
	int32 ResX = 0;
	int32 ResY = 0;
	for (const ULandscapeComponent* Comp : LandscapeComponents)
	{
		ResX = (std::max)(ResX, Comp->GetSectionBaseX() + Q + 1);
		ResY = (std::max)(ResY, Comp->GetSectionBaseY() + Q + 1);
	}

	// 이웃끼리 경계 정점을 공유하므로, 각자 가진 (Q+1)^2 높이를 제자리에 쓰면 원래 전체 배열이 된다.
	// 빠진 컴포넌트 자리는 높이 0(32768)으로 둔다
	TArray<uint16> GlobalHeights;
	GlobalHeights.SetNum(ResX * ResY);
	for (uint16& Height : GlobalHeights)
		Height = 32768;

	const int32 Verts = Q + 1;
	for (const ULandscapeComponent* Comp : LandscapeComponents)
	{
		const TArray<uint16>& Local = Comp->GetHeights();
		if (Comp->GetComponentSizeQuads() != Q || Local.Num() != Verts * Verts)
			continue;
		for (int32 ly = 0; ly < Verts; ++ly)
		{
			for (int32 lx = 0; lx < Verts; ++lx)
			{
				GlobalHeights[(Comp->GetSectionBaseY() + ly) * ResX + (Comp->GetSectionBaseX() + lx)] = Local[ly * Verts + lx];
			}
		}
	}

	// 모든 높이가 모인 뒤에야 경계 노멀을 이웃 높이로 구할 수 있다
	for (ULandscapeComponent* Comp : LandscapeComponents)
	{
		if (Comp->GetComponentSizeQuads() != Q || Comp->GetHeights().Num() != Verts * Verts)
		{
			KRS_LOG(Warning, "Landscape '{}': 컴포넌트 '{}'의 높이 데이터가 없거나 크기가 달라 그리지 않는다", GetName(), Comp->GetName());
			continue;
		}
		Comp->InitHeights(Comp->GetSectionBaseX(), Comp->GetSectionBaseY(), Q, GlobalHeights, ResX, ResY);
	}

	// 저장된 UV 타일 설정을 컴포넌트에 다시 나눠 준다. 값이 잘못됐으면 기본값으로 되돌린다
	if (!FLandscapeUVParams::AreTilingSettingsValid(TileWorldSize, TilingOffset))
	{
		KRS_LOG(Warning, "Landscape '{}': TileWorldSize/TilingOffset 값이 잘못되어 기본값을 쓴다", GetName());
		TileWorldSize = FVector2(1000.0f, 1000.0f);
		TilingOffset = FVector2();
	}
	for (ULandscapeComponent* Comp : LandscapeComponents)
		Comp->SetUVSettings(TileWorldSize, TilingOffset);

	ComponentSizeQuads = Q;
	ComponentCountX = (ResX - 1) / Q;
	ComponentCountY = (ResY - 1) / Q;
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

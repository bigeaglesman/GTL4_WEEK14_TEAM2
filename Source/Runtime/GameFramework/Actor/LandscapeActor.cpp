#include "EnginePCH.h"
#include "LandscapeActor.h"
#include "Components/LandscapeComponent.h"

#include <algorithm>

ALandscape::ALandscape() 
{
	SetRootComponent(CreateDefaultSubobject<USceneComponent>("LandscapeRoot"));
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

			// 자기 영역 복사와 메시 생성은 컴포넌트가 한다. 경계 노멀에 이웃 높이가 필요해서 전체 배열을 넘긴다.
			Comp->InitHeights(cx * Q, cy * Q, Q, Heights, ResX, ResY);
			LandscapeComponents.Add(Comp);
		}
	}
}

#include "EnginePCH.h"
#include "LandscapeActor.h"
#include "Components/LandscapeComponent.h"

ALandscape::ALandscape() 
{
	SetRootComponent(CreateDefaultSubobject<USceneComponent>("LandscapeRoot"));
}

void ALandscape::Serialize(FStructuredArchive::FRecord Record)
{
	Super::Serialize(Record);

	FArchive& Ar = Record.GetUnderlyingArchive();
	Record << SA_VALUE("LandscapeComponentSizeQuads", ComponentSizeQuads)
	       << SA_VALUE("LandscapeComponentCountX", ComponentCountX)
	       << SA_VALUE("LandscapeComponentCountY", ComponentCountY);

	// 컴포넌트는 Actor가 불러왔으니, 목록만 다시 채운다
	if (Ar.IsLoading())
	{
		LandscapeComponents.Empty();
		for (UActorComponent* Component : GetComponents())
		{
			if (auto* LandscapeComp = Cast<ULandscapeComponent>(Component))
				LandscapeComponents.Add(LandscapeComp);
		}
	}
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

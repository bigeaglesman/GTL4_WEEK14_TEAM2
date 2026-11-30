#include "EnginePCH.h"
#include "LandscapeActor.h"
#include "Components/LandscapeComponent.h"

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

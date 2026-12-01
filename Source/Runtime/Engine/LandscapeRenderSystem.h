#pragma once

#include "EnginePCH.h"

class FLandscapeSceneProxy;

// 한 랜드스케이프(ALandscape)에 속한 섹션 프록시들을 섹션 좌표로 찾게 해 주는 렌더 쪽 등록부.
// UE의 FLandscapeRenderSystem 대응. Geomorphing에서 경계 정점은 이웃 섹션의 연속 LOD를 알아야 하므로,
// 프록시가 자기 좌표 ±1의 이웃 프록시를 여기서 찾아 그 LOD를 직접 계산한다.
// 같은 랜드스케이프의 프록시들이 TSharedPtr로 공유 소유하고, 마지막 프록시가 사라지면 해제된다.
class FLandscapeRenderSystem
{
public:
	// LandscapeKey: 섹션들이 속한 랜드스케이프를 구분하는 값 (소유 액터 주소)
	static TSharedPtr<FLandscapeRenderSystem> FindOrCreate(const void* LandscapeKey);

	// 같은 좌표에 이미 다른 프록시가 있으면 덮어쓴다 (렌더 상태를 다시 만들 때 새 프록시가 먼저 생길 수 있다)
	void RegisterSection(int32 SectionX, int32 SectionY, FLandscapeSceneProxy* Proxy);
	// 자기가 등록한 경우에만 지운다. 이미 새 프록시가 덮어썼으면 그대로 둔다
	void UnregisterSection(int32 SectionX, int32 SectionY, const FLandscapeSceneProxy* Proxy);
	FLandscapeSceneProxy* FindSection(int32 SectionX, int32 SectionY) const;

private:
	static uint64 MakeSectionKey(int32 SectionX, int32 SectionY);

	// 프록시의 수명은 렌더러가 관리한다. 여기서는 가리키기만 하고, 프록시가 소멸자에서 스스로 지운다
	TMap<uint64, FLandscapeSceneProxy*> Sections;
};

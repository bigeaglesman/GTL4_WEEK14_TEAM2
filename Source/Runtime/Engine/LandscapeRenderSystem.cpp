#include "EnginePCH.h"
#include "LandscapeRenderSystem.h"

TSharedPtr<FLandscapeRenderSystem> FLandscapeRenderSystem::FindOrCreate(const void* LandscapeKey)
{
	// FLandscapeSharedBuffers와 같은 방식: 캐시는 약한 참조만 들고, 실제 소유는 프록시들이 한다
	static TMap<uintptr_t, TWeakPtr<FLandscapeRenderSystem>> Cache;
	TWeakPtr<FLandscapeRenderSystem>& Slot = Cache.FindOrAdd(reinterpret_cast<uintptr_t>(LandscapeKey));
	TSharedPtr<FLandscapeRenderSystem> System = Slot.lock();
	if (!System)
	{
		System = MakeShared<FLandscapeRenderSystem>();
		Slot = System;
	}
	return System;
}

uint64 FLandscapeRenderSystem::MakeSectionKey(int32 SectionX, int32 SectionY)
{
	return (static_cast<uint64>(static_cast<uint32>(SectionX)) << 32) | static_cast<uint32>(SectionY);
}

void FLandscapeRenderSystem::RegisterSection(int32 SectionX, int32 SectionY, FLandscapeSceneProxy* Proxy)
{
	Sections.FindOrAdd(MakeSectionKey(SectionX, SectionY)) = Proxy;
}

void FLandscapeRenderSystem::UnregisterSection(int32 SectionX, int32 SectionY, const FLandscapeSceneProxy* Proxy)
{
	const uint64 Key = MakeSectionKey(SectionX, SectionY);
	FLandscapeSceneProxy* const* Found = Sections.Find(Key);
	if (Found && *Found == Proxy)
		Sections.Remove(Key);
}

FLandscapeSceneProxy* FLandscapeRenderSystem::FindSection(int32 SectionX, int32 SectionY) const
{
	FLandscapeSceneProxy* const* Found = Sections.Find(MakeSectionKey(SectionX, SectionY));
	return Found ? *Found : nullptr;
}

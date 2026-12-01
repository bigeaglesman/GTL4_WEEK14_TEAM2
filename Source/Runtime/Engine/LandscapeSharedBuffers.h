#pragma once
#include "EnginePCH.h"
#include "Render/Buffer.h"

// 같은 ComponentSizeQuads를 쓰는 모든 랜드스케이프 프록시가 함께 쓰는 LOD별 인덱스 버퍼.
// 인덱스는 각 프록시의 (Q+1)^2 LOD0 정점 버퍼를 Step(=2^LOD) 간격으로 건너뛰며 가리킨다.
// UE의 FLandscapeSharedBuffers에 대응한다. UE는 FRefCountedObject + SharedBuffersMap으로 관리하고,
// 여기서는 같은 일을 TSharedPtr(프록시가 공유 소유) + TWeakPtr 캐시(수명에 관여하지 않음)로 한다.
class FLandscapeSharedBuffers
{
public:
	// 같은 Q의 버퍼가 살아 있으면 그것을, 없으면 새로 만들어 돌려준다.
	// 마지막 프록시가 TSharedPtr를 놓으면 버퍼가 해제되고, 다음 요청 때 다시 만든다.
	static TSharedPtr<FLandscapeSharedBuffers> FindOrCreate(int32 InComponentSizeQuads);

	explicit FLandscapeSharedBuffers(int32 InComponentSizeQuads);

	int32 GetComponentSizeQuads() const { return Q; }
	int32 GetNumLODs() const { return IndexBuffers.Num(); }
	FIndexBuffer* GetIndexBuffer(int32 LOD) const { return IndexBuffers[LOD].get(); }

private:
	int32 Q = 0;
	TArray<TUniquePtr<FIndexBuffer>> IndexBuffers;
};

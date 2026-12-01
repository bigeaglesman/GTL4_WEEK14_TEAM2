#include "EnginePCH.h"
#include "LandscapeSharedBuffers.h"
#include "Render/RenderCommand.h"

TSharedPtr<FLandscapeSharedBuffers> FLandscapeSharedBuffers::FindOrCreate(int32 InComponentSizeQuads)
{
	// UE의 FLandscapeComponentSceneProxy::SharedBuffersMap 자리. 약한 참조만 가지므로 버퍼 수명에 관여하지 않는다.
	// 함수 안 static이라 첫 호출 때 만들어지고, 다른 static 객체와의 초기화 순서 문제가 없다.
	static TMap<int32, TWeakPtr<FLandscapeSharedBuffers>> Cache;

	TWeakPtr<FLandscapeSharedBuffers>& Slot = Cache.FindOrAdd(InComponentSizeQuads);
	TSharedPtr<FLandscapeSharedBuffers> Shared = Slot.lock();
	if (!Shared)
	{
		Shared = MakeShared<FLandscapeSharedBuffers>(InComponentSizeQuads);
		//shared를 이용해서 weak를 생성
		Slot = Shared;
	}
	return Shared;
}

FLandscapeSharedBuffers::FLandscapeSharedBuffers(int32 InComponentSizeQuads)
    : Q(InComponentSizeQuads)
{

	const int32 Verts = Q + 1;

	// Q = 8이면 Step = 1, 2, 4, 8 -> LOD 0, 1, 2, 3
	// Step이 Q를 나누어떨어뜨리지 못하면 마지막 칸이 경계를 넘어 다음 줄 정점을 가리키므로 거기서 멈춘다.
	// (Q = 63이면 LOD 0만 만들어진다)
	for (int32 Step = 1; Step <= Q && Q % Step == 0; Step *= 2)
	{
		const int32 Cells = Q / Step; // 한 변의 셀 수: 8, 4, 2, 1

		TArray<uint32> Indices;
		Indices.Reserve(static_cast<uint32>(Cells * Cells * 6));

		for (int32 y = 0; y < Q; y += Step)
		{
			for (int32 x = 0; x < Q; x += Step)
			{
				const uint32 V00 = static_cast<uint32>(y * Verts + x);
				const uint32 V10 = V00 + static_cast<uint32>(Step);
				const uint32 V01 = V00 + static_cast<uint32>(Step * Verts);
				const uint32 V11 = V01 + static_cast<uint32>(Step);

				Indices.Add(V00);
				Indices.Add(V10);
				Indices.Add(V11);
				Indices.Add(V00);
				Indices.Add(V11);
				Indices.Add(V01);
			}
		}

		IndexBuffers.Add(RenderCommand::CreateStaticIndexBuffer(Indices.GetData(), static_cast<uint32>(Indices.Num())));
	}
}

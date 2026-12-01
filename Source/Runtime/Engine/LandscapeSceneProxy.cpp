#include "EnginePCH.h"
#include "LandscapeSceneProxy.h"

#include "Components/LandscapeComponent.h"
#include "Engine/LandscapeRenderSystem.h"
#include "Engine/LandscapeSharedBuffers.h"
#include "GameFramework/Actor/LandscapeActor.h"
#include "Render/RenderCommand.h"
#include "Render/RenderPacket.h"

#include <algorithm>
#include <cmath>
#include <cstring>

FLandscapeSceneProxy::FLandscapeSceneProxy(ULandscapeComponent* InComponent)
    : FPrimitiveSceneProxy(InComponent)
{
}

// TSharedPtr 멤버들이 완전한 타입에서 파괴되도록 소멸자를 cpp에 둔다.
// 등록부는 이 프록시를 원시 포인터로 가리키므로, 파괴되기 전에 먼저 빠진다.
FLandscapeSceneProxy::~FLandscapeSceneProxy()
{
	UnregisterSection();
}

void FLandscapeSceneProxy::RegisterSection(const ULandscapeComponent& Landscape)
{
	const int32 Q = Landscape.GetComponentSizeQuads();
	const int32 NewX = Landscape.GetSectionBaseX() / Q;
	const int32 NewY = Landscape.GetSectionBaseY() / Q;
	if (bSectionRegistered && NewX == SectionX && NewY == SectionY)
		return;

	UnregisterSection();
	if (!RenderSystem)
	{
		const AActor* Owner = Landscape.GetOwner();
		RenderSystem = FLandscapeRenderSystem::FindOrCreate(Owner ? static_cast<const void*>(Owner) : static_cast<const void*>(&Landscape));
	}
	SectionX = NewX;
	SectionY = NewY;
	RenderSystem->RegisterSection(SectionX, SectionY, this);
	bSectionRegistered = true;
}

void FLandscapeSceneProxy::UnregisterSection()
{
	if (bSectionRegistered && RenderSystem)
		RenderSystem->UnregisterSection(SectionX, SectionY, this);
	bSectionRegistered = false;
}

void FLandscapeSceneProxy::RebuildVertexBuffer(const ULandscapeComponent& Landscape)
{
	const TArray<FLandscapeVertex>& Vertices = Landscape.GetRenderVertices();
	VertexBuffer = RenderCommand::CreateStaticVertexBuffer(
	    Vertices.GetData(), sizeof(FLandscapeVertex) * static_cast<uint32>(Vertices.Num()), sizeof(FLandscapeVertex));

	// 셰이더의 StructuredBuffer<uint>에 맞춰 높이 하나를 uint 하나로 넓힌다 (Q = 64면 4,225개, 17KB)
	const TArray<uint16>& Heights = Landscape.GetHeights();
	TArray<uint32> HeightWords;
	HeightWords.SetNum(Heights.Num());
	for (int32 Index = 0; Index < Heights.Num(); ++Index)
		HeightWords[Index] = Heights[Index];
	HeightBuffer = RenderCommand::CreateDynamicStructuredBuffer(static_cast<uint32>(HeightWords.Num()), sizeof(uint32));
	if (HeightBuffer)
		RenderCommand::UpdateBufferData(HeightBuffer.get(), HeightWords.GetData(), sizeof(uint32) * static_cast<uint32>(HeightWords.Num()));

	BuiltRenderDataVersion = Landscape.GetRenderDataVersion();
}

void FLandscapeSceneProxy::UpdateRenderState()
{
	RenderState.reset();
	LandscapeResources.reset();
	UpdateCommonFlags();

	const ULandscapeComponent* Landscape = static_cast<const ULandscapeComponent*>(GetComponent());
	if (Landscape->GetRenderVertices().IsEmpty())
		return;

	// Q가 바뀌었으면(다시 임포트) 그 크기의 공유 버퍼로 갈아탄다. 이전 버퍼는 다른 프록시가 안 쓰면 여기서 해제된다
	const int32 Q = Landscape->GetComponentSizeQuads();
	if (!SharedBuffers || SharedBuffers->GetComponentSizeQuads() != Q)
		SharedBuffers = FLandscapeSharedBuffers::FindOrCreate(Q);

	// 머티리얼·가시성만 바뀐 경우에도 이 함수가 불리므로, 높이가 바뀌었을 때만 정점·높이 버퍼를 다시 올린다
	if (!VertexBuffer || !HeightBuffer || BuiltRenderDataVersion != Landscape->GetRenderDataVersion())
		RebuildVertexBuffer(*Landscape);

	if (!MorphParamsBuffer)
	{
		MorphParamsBuffer = RenderCommand::CreateConstantBuffer(sizeof(FLandscapeMorphParams));
		bMorphParamsUploaded = false;
	}

	if (const ALandscape* Owner = Cast<ALandscape>(Landscape->GetOwner()))
		LOD0ScreenSize = Owner->GetLOD0ScreenSize();

	RegisterSection(*Landscape);

	// LOD마다 팩토리를 미리 묶어 둔다. 그릴 때는 고른 LOD의 팩토리만 패킷에 싣는다
	NumLODs = (std::min)(SharedBuffers->GetNumLODs(), MaxLODs);
	const FLandscapeUVParams UVParams = Landscape->BuildUVParams();
	for (int32 LOD = 0; LOD < NumLODs; ++LOD)
	{
		if (!VertexFactories[LOD].Init(VertexBuffer.get(), SharedBuffers->GetIndexBuffer(LOD),
		    HeightBuffer.get(), MorphParamsBuffer.get(), UVParams))
		{
			NumLODs = 0;
			return;
		}
	}

	if (NumLODs == 0 || !VertexFactories[0].IsValid() || !HeightBuffer || !MorphParamsBuffer)
		return;

	// 섹션 하나: 머티리얼과 LOD 0 기준 인덱스 수. 실제 그릴 인덱스 수는 GetDynamicMeshElements가 LOD에 맞춰 넣는다
	auto State = MakeShared<FMeshRenderState>();
	State->Sections.Add({Landscape->GetLandscapeMaterial(), 0, SharedBuffers->GetIndexBuffer(0)->GetIndexCount()});
	LandscapeResources = Landscape->GetLandscapeResources();
	RenderState = State;
}

const FLandscapeSceneProxy::FLODView& FLandscapeSceneProxy::ResolveLODView(const FViewContext& View)
{
	// 그림자 패스는 카메라 정보 없이 FViewContext()로 부른다. UE처럼 그림자는 메인 뷰가 고른 LOD를 따른다
	if (View.ProjectionScaleSquared > 0.0f)
	{
		LiveLODView.CameraPosition = View.CameraPosition;
		LiveLODView.ProjectionScaleSquared = View.ProjectionScaleSquared;
		LiveLODView.bOrthographic = View.bOrthographic;
		LiveLODView.bValid = true;
	}

	if (bFreezeLOD)
	{
		// 켠 뒤 처음 들어온 뷰를 붙잡는다. 모든 섹션이 같은 카메라로 계산하므로 얼린 상태에서도 경계가 서로 맞는다
		if (!FrozenLODView.bValid)
			FrozenLODView = LiveLODView;
		return FrozenLODView;
	}
	FrozenLODView.bValid = false;
	return LiveLODView;
}

float FLandscapeSceneProxy::ComputeLODValue(const FLODView& LODView) const
{
	const float MaxLOD = static_cast<float>((std::max)(NumLODs - 1, 0));
	if (!LODView.bValid || NumLODs <= 1)
		return 0.0f;

	// 화면 크기 S = P * R / D. 제곱근을 피하려고 제곱끼리 계산한다
	const FAABB& WorldBounds = GetBounds();
	float ScreenSizeSquared = LODView.ProjectionScaleSquared * WorldBounds.Extent.SizeSquared();
	if (!LODView.bOrthographic)
	{
		// 직교 투영은 거리와 상관없이 크기가 같으므로 거리로 나누지 않는다. 카메라가 바운드 안에 들어와도 0으로 나누지 않게 1로 막는다
		const float DistanceSquared = (std::max)((WorldBounds.Center - LODView.CameraPosition).SizeSquared(), 1.0f);
		ScreenSizeSquared /= DistanceSquared;
	}
	if (ScreenSizeSquared <= 0.0f)
		return MaxLOD;

	// 화면 크기가 절반이 될 때마다 LOD 하나: log2(S0 / S) = 0.5 * log2(S0^2 / S^2).
	// 정수로 내리지 않는다. 소수부가 Geomorphing의 모핑 정도가 된다
	const float LODValue = 0.5f * std::log2(LOD0ScreenSize * LOD0ScreenSize / ScreenSizeSquared);
	return std::clamp(LODValue, 0.0f, MaxLOD);
}

FLandscapeMorphParams FLandscapeSceneProxy::BuildMorphParams(const FLODView& LODView) const
{
	FLandscapeMorphParams Params;
	Params.SectionLODValue = ComputeLODValue(LODView);
	Params.MaxLOD = static_cast<float>((std::max)(NumLODs - 1, 0));

	// UE의 ComputeSectionsLODForView가 섹션마다 구해 두는 이웃 LOD 자리. 여기서는 이웃 프록시의 값을 직접 계산한다.
	// 경계는 둘 중 거친 쪽(큰 값)에 맞춘다. 이웃도 같은 두 값으로 max를 구하므로 양쪽 경계 정점이 같은 높이로 간다.
	// 이웃이 없으면(지형 가장자리) 내 값을 그대로 쓴다
	static constexpr int32 Offsets[4][2] = {{-1, 0}, {1, 0}, {0, -1}, {0, 1}};
	for (int32 Edge = 0; Edge < 4; ++Edge)
	{
		const FLandscapeSceneProxy* Neighbor =
		    RenderSystem ? RenderSystem->FindSection(SectionX + Offsets[Edge][0], SectionY + Offsets[Edge][1]) : nullptr;
		const float NeighborLOD = Neighbor ? Neighbor->ComputeLODValue(LODView) : Params.SectionLODValue;
		Params.EdgeLODValues[Edge] = (std::max)(Params.SectionLODValue, NeighborLOD);
	}
	return Params;
}

void FLandscapeSceneProxy::UploadMorphParams(const FLandscapeMorphParams& Params)
{
	// 뷰가 하나뿐이면 카메라가 멈춰 있는 동안 값이 같으므로 다시 올리지 않는다
	if (bMorphParamsUploaded && std::memcmp(&UploadedMorphParams, &Params, sizeof(Params)) == 0)
		return;
	RenderCommand::UpdateBufferData(MorphParamsBuffer.get(), &Params, sizeof(Params));
	UploadedMorphParams = Params;
	bMorphParamsUploaded = true;
}

void FLandscapeSceneProxy::GetDynamicMeshElements(FRenderQueue& Queue, const FViewContext& View)
{
	if (!RenderState || NumLODs == 0 || !MorphParamsBuffer)
		return;

	// 뷰포트는 패킷 모으기 → 그리기를 차례로 끝내고 다음 뷰포트로 넘어가므로, 상수 버퍼를 여기서 갱신해도 이 뷰의 그리기에 쓰인다
	const FLandscapeMorphParams Params = BuildMorphParams(ResolveLODView(View));
	UploadMorphParams(Params);

	const int32 LOD = std::clamp(static_cast<int32>(std::floor(Params.SectionLODValue)), 0, NumLODs - 1);
	const FLandscapeVertexFactory& VertexFactory = VertexFactories[LOD];
	if (!VertexFactory.IsValid())
		return;
	LastRenderedLOD = LOD;

	for (int32 Index = 0; Index < RenderState->Sections.Num(); ++Index)
	{
		const FCachedMeshSection& Section = GetSection(Index);
		FRenderPacket& Packet = Queue.AddDefaulted_GetRef();
		Packet.Proxy = this;
		Packet.VertexFactory = &VertexFactory;
		Packet.Material = Section.Material;
		Packet.LandscapeResources = LandscapeResources;
		Packet.LandscapeLOD = LOD;
		Packet.StartIndex = Section.StartIndex;
		Packet.IndexCount = VertexFactory.GetIndexBuffer()->GetIndexCount();
	}
}

#include "EnginePCH.h"
#include "Components/LandscapeComponent.h"

#include "Asset/AssetManager.h"
#include "Collision/Ray.h"
#include "Engine/LandscapeSceneProxy.h"
#include "Render/Material.h"
#include "Render/Vertex.h"
#include "Engine/LandscapeSharedBuffers.h"

#include <algorithm>
#include <cmath>

namespace
{
	// 하이트맵 16bit 값 → 로컬 높이. 32768이 높이 0이고, 1 단위가 1/128이다 (UE LANDSCAPE_ZSCALE).
	// 셰이더(VF_Landscape.hlsli)와 같은 식이어야 피킹 결과가 화면과 맞는다.
	constexpr float GLandscapeZScale = 1.0f / 128.0f;
	constexpr float GLandscapeMidValue = 32768.0f;

	float ToLocalHeight(uint16 Height)
	{
		return (static_cast<float>(Height) - GLandscapeMidValue) * GLandscapeZScale;
	}

	int8 PackSnorm8(float Value)
	{
		return static_cast<int8>(std::lround(std::clamp(Value, -1.0f, 1.0f) * 127.0f));
	}
}

ULandscapeComponent::ULandscapeComponent()
{
	// 충돌은 아직 없다. 물리 바디를 만들지 않도록 꺼 둔다. (에디터 피킹은 LineTraceComponentLocal로 따로 한다)
	SetUseDefaultCollision(false);
	SetCollisionEnabled(ECollisionEnabled::NoCollision);
}

ULandscapeComponent::~ULandscapeComponent() = default;

FPrimitiveSceneProxy* ULandscapeComponent::CreateSceneProxy()
{
	return new FLandscapeSceneProxy(this);
}

UMaterial* ULandscapeComponent::GetLandscapeMaterial() const
{
	return LandscapeMaterial ? LandscapeMaterial : UAssetManager::GetAssetByPath<UMaterial>("DefaultMaterial");
}

void ULandscapeComponent::SetLandscapeMaterial(UMaterial* InMaterial)
{
	if (LandscapeMaterial == InMaterial)
		return;
	LandscapeMaterial = InMaterial;
	MarkRenderStateDirty();
}

void ULandscapeComponent::InitHeights(int32 InSectionBaseX, int32 InSectionBaseY, int32 InComponentSizeQuads,
                                      const TArray<uint16>& GlobalHeights, int32 GlobalResolutionX, int32 GlobalResolutionY)
{
	SectionBaseX = InSectionBaseX;
	SectionBaseY = InSectionBaseY;
	//한 컴포넌트의 한 변에 쿼드가 몇개인지
	ComponentSizeQuads = InComponentSizeQuads;

	// 자기 영역 (Q+1)^2 개를 복사한다. 이웃 조각과 경계 정점을 공유한다.
	const int32 Verts = ComponentSizeQuads + 1;
	Heights.SetNum(Verts * Verts);
	for (int32 ly = 0; ly < Verts; ++ly)
	{
		for (int32 lx = 0; lx < Verts; ++lx)
		{
			Heights[ly * Verts + lx] = GlobalHeights[(SectionBaseY + ly) * GlobalResolutionX + (SectionBaseX + lx)];
		}
	}

	BuildRenderData(GlobalHeights, GlobalResolutionX, GlobalResolutionY);
}

void ULandscapeComponent::BuildRenderData(const TArray<uint16>& GlobalHeights, int32 GlobalResolutionX, int32 GlobalResolutionY)
{
	const int32 Q = ComponentSizeQuads;
	const int32 Verts = Q + 1;

	// 전체 격자 좌표의 높이. 이웃 조각의 값도 여기서 읽는다.
	auto GlobalHeightAt = [&](int32 gx, int32 gy)
	{
		return ToLocalHeight(GlobalHeights[gy * GlobalResolutionX + gx]);
	};

	TArray<FLandscapeVertex>& Vertices = RenderVertices;
	Vertices.SetNum(Verts * Verts);

	float MinZ = FLT_MAX;
	float MaxZ = -FLT_MAX;

	for (int32 ly = 0; ly < Verts; ++ly)
	{
		for (int32 lx = 0; lx < Verts; ++lx)
		{
			const int32 gx = SectionBaseX + lx;
			const int32 gy = SectionBaseY + ly;
			const uint16 Height = Heights[ly * Verts + lx];
			const float Z = ToLocalHeight(Height);
			MinZ = (std::min)(MinZ, Z);
			MaxZ = (std::max)(MaxZ, Z);

			// 중앙차분: 양옆 이웃의 높이 차 / 두 이웃 사이 거리.
			// 지형 가장자리에서는 한쪽 이웃이 없으므로 거리가 1이 되어 전진·후진 차분이 된다.
			const int32 Left = (std::max)(gx - 1, 0);
			const int32 Right = (std::min)(gx + 1, GlobalResolutionX - 1);
			const int32 Down = (std::max)(gy - 1, 0);
			const int32 Up = (std::min)(gy + 1, GlobalResolutionY - 1);
			const float DzDx = (GlobalHeightAt(Right, gy) - GlobalHeightAt(Left, gy)) / static_cast<float>((std::max)(Right - Left, 1));
			const float DzDy = (GlobalHeightAt(gx, Up) - GlobalHeightAt(gx, Down)) / static_cast<float>((std::max)(Up - Down, 1));

			// 높이장 z = f(x, y)의 법선은 (-df/dx, -df/dy, 1)을 정규화한 것이다. z는 셰이더가 복원한다.
			const FVector Normal = FVector(-DzDx, -DzDy, 1.0f).Normalized();

			FLandscapeVertex& Vertex = Vertices[ly * Verts + lx];
			Vertex.GridX = static_cast<uint16>(lx);
			Vertex.GridY = static_cast<uint16>(ly);
			Vertex.Height = Height;
			Vertex.ComponentSizeQuads = static_cast<uint16>(Q);
			Vertex.NormalX = PackSnorm8(Normal.X);
			Vertex.NormalY = PackSnorm8(Normal.Y);
		}
	}

	// 인덱스는 Q에만 의존하므로 여기서 만들지 않는다. 프록시가 FLandscapeSharedBuffers에서 LOD별로 받아 쓴다.

	LocalBounds = FBox(FVector(0.0f, 0.0f, MinZ), FVector(static_cast<float>(Q), static_cast<float>(Q), MaxZ));
	++RenderDataVersion;

	// 프록시가 바뀐 버전을 보고 정점 버퍼를 다시 올리고, 바뀐 Bounds로 컬링하게 한다
	MarkRenderStateDirty();
	OnTransformDirty();
}

FVector ULandscapeComponent::GetLocalPosition(int32 LocalX, int32 LocalY) const
{
	const int32 Verts = ComponentSizeQuads + 1;
	return FVector(static_cast<float>(LocalX), static_cast<float>(LocalY), ToLocalHeight(Heights[LocalY * Verts + LocalX]));
}

bool ULandscapeComponent::LineTraceComponentLocal(const FRay& LocalRay, float& OutT)
{
	if (Heights.IsEmpty())
		return false;

	// 조각의 상자에 안 닿으면 삼각형을 볼 필요가 없다
	float BoxT = 0.0f;
	if (!RayIntersectsAABB(LocalRay, LocalBounds.Min, LocalBounds.Max, BoxT) || BoxT > OutT)
		return false;

	const int32 Q = ComponentSizeQuads;
	bool bHit = false;
	for (int32 y = 0; y < Q; ++y)
	{
		for (int32 x = 0; x < Q; ++x)
		{
			const FVector P00 = GetLocalPosition(x, y);
			const FVector P10 = GetLocalPosition(x + 1, y);
			const FVector P01 = GetLocalPosition(x, y + 1);
			const FVector P11 = GetLocalPosition(x + 1, y + 1);

			float T = FLT_MAX;
			if (RayIntersectsTriangle(LocalRay, P00, P10, P11, T) && T < OutT)
			{
				OutT = T;
				bHit = true;
			}
			T = FLT_MAX;
			if (RayIntersectsTriangle(LocalRay, P00, P11, P01, T) && T < OutT)
			{
				OutT = T;
				bHit = true;
			}
		}
	}
	return bHit;
}

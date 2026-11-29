#include "EnginePCH.h"
#include "Components/LandscapeComponent.h"

#include "Asset/AssetManager.h"
#include "Collision/Ray.h"
#include "Engine/LandscapeSceneProxy.h"
#include "Render/Material.h"
#include "Render/RenderCommand.h"
#include "Render/Vertex.h"
#include "Engine/World.h"
#include "Physics/BodySetup.h"
#include "Physics/PhysScene.h"
#include <PxPhysicsAPI.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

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

	// uint16 배열 <-> base64 문자열. 씬 JSON에 높이를 작게 담기 위해 쓴다 (숫자 배열로 쓰면 훨씬 커진다)
	constexpr char GBase64Chars[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

	FString EncodeHeights(const TArray<uint16>& Values)
	{
		const uint8* Bytes = reinterpret_cast<const uint8*>(Values.GetData());
		const size_t Size = static_cast<size_t>(Values.Num()) * sizeof(uint16);
		FString Out;
		Out.reserve((Size + 2) / 3 * 4);
		for (size_t i = 0; i < Size; i += 3)
		{
			const uint32 B0 = Bytes[i];
			const uint32 B1 = (i + 1 < Size) ? Bytes[i + 1] : 0;
			const uint32 B2 = (i + 2 < Size) ? Bytes[i + 2] : 0;
			const uint32 Triple = (B0 << 16) | (B1 << 8) | B2;
			Out.push_back(GBase64Chars[(Triple >> 18) & 63]);
			Out.push_back(GBase64Chars[(Triple >> 12) & 63]);
			Out.push_back(i + 1 < Size ? GBase64Chars[(Triple >> 6) & 63] : '=');
			Out.push_back(i + 2 < Size ? GBase64Chars[Triple & 63] : '=');
		}
		return Out;
	}

	bool DecodeHeights(const FString& Text, int32 ExpectedCount, TArray<uint16>& OutValues)
	{
		int32 Table[256];
		for (int32& Entry : Table)
			Entry = -1;
		for (int32 i = 0; i < 64; ++i)
			Table[static_cast<uint8>(GBase64Chars[i])] = i;

		const size_t ExpectedBytes = static_cast<size_t>(ExpectedCount) * sizeof(uint16);
		TArray<uint8> Bytes;
		Bytes.Reserve(static_cast<int32>(Text.size() / 4 * 3));
		uint32 Buffer = 0;
		int32 Bits = 0;
		for (const char Ch : Text)
		{
			if (Ch == '=')
				break;
			const int32 Value = Table[static_cast<uint8>(Ch)];
			if (Value < 0)
				return false;
			Buffer = (Buffer << 6) | static_cast<uint32>(Value);
			Bits += 6;
			if (Bits >= 8)
			{
				Bits -= 8;
				Bytes.Add(static_cast<uint8>((Buffer >> Bits) & 0xFF));
			}
		}
		if (static_cast<size_t>(Bytes.Num()) != ExpectedBytes)
			return false;

		OutValues.SetNum(ExpectedCount);
		std::memcpy(OutValues.GetData(), Bytes.GetData(), ExpectedBytes);
		return true;
	}
}

ULandscapeComponent::ULandscapeComponent()
{
	// 움직이지 않는 지형. WorldStatic 채널이고 모두 막는다 (BlockAll 프리셋).
	// 루트가 아닌 컴포넌트가 바디를 가지려면 Static이어야 한다 (PrimitiveComponent::CanHavePhysicsBody).
	SetUseDefaultCollision(false);
	BodyInstance.SetCollisionProfileName(FName("BlockAll"));
	BodyInstance.bSimulatePhysics = false;
	SetMobility(EComponentMobility::Static);
}

ULandscapeComponent::~ULandscapeComponent()
{
	// 기반 클래스 소멸자는 이 클래스의 OnDestroyPhysicsState를 부를 수 없으므로 먼저 정리한다
	DestroyPhysicsState();
	ReleasePhysicsHeightField();
}

UBodySetup* ULandscapeComponent::GetBodySetup() const
{
	if (!LandscapeBodySetup)
		LandscapeBodySetup = NewObject<UBodySetup>(const_cast<ULandscapeComponent*>(this));
	return LandscapeBodySetup;
}

bool ULandscapeComponent::ShouldCreatePhysicsState() const
{
	// 높이필드는 바디를 만들 때 쿠킹하므로, 형상이 아직 없어도 높이만 있으면 만든다
	const UWorld* World = GetWorld();
	if (GetCollisionEnabled() == ECollisionEnabled::NoCollision || !World || !World->IsPhysicsActive() || Heights.IsEmpty())
		return false;
	return CanHavePhysicsBody();
}

bool ULandscapeComponent::OnCreatePhysicsState()
{
	FPhysScene* Scene = GetWorld() ? GetWorld()->GetPhysicsScene() : nullptr;
	if (!Scene || !BuildPhysicsHeightField(*Scene))
	{
		KRS_LOG(Error, "[Physics] {}: heightfield creation failed.", GetName());
		return false;
	}
	if (!Super::OnCreatePhysicsState())
	{
		ReleasePhysicsHeightField();
		return false;
	}
	return true;
}

void ULandscapeComponent::OnDestroyPhysicsState()
{
	// 바디(Shape)를 먼저 없앤 뒤 높이필드를 놓는다
	Super::OnDestroyPhysicsState();
	ReleasePhysicsHeightField();
}

bool ULandscapeComponent::BuildPhysicsHeightField(FPhysScene& Scene)
{
	ReleasePhysicsHeightField();

	const int32 Verts = ComponentSizeQuads + 1;
	physx::PxPhysics* Physics = Scene.GetPhysics();
	if (!Physics || Verts < 2 || Heights.Num() != Verts * Verts)
		return false;

	// uint16 높이(32768이 0) → int16 샘플. 재질 번호는 0 하나뿐이다.
	// 대각선은 렌더링 삼각형과 같게 (행,열)에서 (행+1,열+1)로 잇는다: 모든 샘플에 tessFlag를 켠다.
	std::vector<physx::PxHeightFieldSample> Samples(static_cast<size_t>(Verts) * Verts);
	std::memset(Samples.data(), 0, Samples.size() * sizeof(physx::PxHeightFieldSample));
	for (int32 Index = 0; Index < Verts * Verts; ++Index)
	{
		Samples[Index].height = static_cast<physx::PxI16>(static_cast<int32>(Heights[Index]) - 32768);
		Samples[Index].setTessFlag();
	}

	// 행 = 로컬 Y, 열 = 로컬 X. Heights[y * Verts + x]가 row * nbColumns + column과 일치한다.
	physx::PxHeightFieldDesc Desc;
	Desc.nbRows = static_cast<physx::PxU32>(Verts);
	Desc.nbColumns = static_cast<physx::PxU32>(Verts);
	Desc.format = physx::PxHeightFieldFormat::eS16_TM;
	Desc.samples.data = Samples.data();
	Desc.samples.stride = sizeof(physx::PxHeightFieldSample);

	physx::PxCookingParams Parameters(Physics->getTolerancesScale());
	physx::PxCooking* Cooking = PxCreateCooking(PX_PHYSICS_VERSION, Physics->getFoundation(), Parameters);
	if (!Cooking)
		return false;
	PhysicsHeightField = Cooking->createHeightField(Desc, Physics->getPhysicsInsertionCallback());
	Cooking->release();
	if (!PhysicsHeightField)
		return false;

	UBodySetup* Setup = GetBodySetup();
	if (!Setup)
	{
		ReleasePhysicsHeightField();
		return false;
	}
	FKHeightFieldElem Element;
	Element.HeightField = PhysicsHeightField;
	Element.HeightScale = GLandscapeZScale; // 샘플 1 = 로컬 높이 1/128
	Element.RowScale = 1.0f;                // 격자 한 칸 = 로컬 1
	Element.ColumnScale = 1.0f;
	Setup->AggGeom.EmptyElements();
	Setup->AggGeom.HeightFieldElems.Add(Element);
	return true;
}

void ULandscapeComponent::ReleasePhysicsHeightField()
{
	if (LandscapeBodySetup)
		LandscapeBodySetup->AggGeom.EmptyElements();
	if (PhysicsHeightField)
	{
		PhysicsHeightField->release();
		PhysicsHeightField = nullptr;
	}
}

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

void ULandscapeComponent::Serialize(FStructuredArchive::FRecord Record)
{
	Super::Serialize(Record);

	FArchive& Ar = Record.GetUnderlyingArchive();
	Record << SA_VALUE("LandscapeSectionBaseX", SectionBaseX)
	       << SA_VALUE("LandscapeSectionBaseY", SectionBaseY)
	       << SA_VALUE("LandscapeComponentSizeQuads", ComponentSizeQuads);

	FString Encoded;
	if (Ar.IsSaving())
		Encoded = EncodeHeights(PaddedHeights);
	Record << SA_VALUE("LandscapePaddedHeights", Encoded);

	if (Ar.IsLoading())
	{
		const int32 PadVerts = ComponentSizeQuads + 3;
		if (ComponentSizeQuads > 0 && DecodeHeights(Encoded, PadVerts * PadVerts, PaddedHeights))
		{
			BuildRenderData();
		}
		else
		{
			PaddedHeights.Empty();
			Heights.Empty();
			if (!Encoded.empty())
				KRS_LOG(Warning, "Landscape 컴포넌트 높이 데이터를 읽지 못했다 (Q={}).", ComponentSizeQuads);
		}
	}
}

void ULandscapeComponent::InitHeights(int32 InSectionBaseX, int32 InSectionBaseY, int32 InComponentSizeQuads,
                                      const TArray<uint16>& GlobalHeights, int32 GlobalResolutionX, int32 GlobalResolutionY)
{
	SectionBaseX = InSectionBaseX;
	SectionBaseY = InSectionBaseY;
	ComponentSizeQuads = InComponentSizeQuads;

	const int32 Verts = ComponentSizeQuads + 1;
	const int32 PadVerts = Verts + 2;

	// 전체 격자의 높이. 지형 바깥은 가장자리 기울기가 이어지도록 선형 외삽한다 (2*끝 - 안쪽).
	// 이러면 중앙차분이 가장자리에서 한쪽 차분과 같은 값이 된다.
	auto GlobalAt = [&](int32 gx, int32 gy) -> float
	{
		return static_cast<float>(GlobalHeights[gy * GlobalResolutionX + gx]);
	};
	auto PaddedAt = [&](int32 gx, int32 gy) -> uint16
	{
		const int32 cy = std::clamp(gy, 0, GlobalResolutionY - 1);
		const int32 cx = std::clamp(gx, 0, GlobalResolutionX - 1);
		float Value;
		if (gx < 0 && GlobalResolutionX > 1)
			Value = 2.0f * GlobalAt(0, cy) - GlobalAt(1, cy);
		else if (gx >= GlobalResolutionX && GlobalResolutionX > 1)
			Value = 2.0f * GlobalAt(GlobalResolutionX - 1, cy) - GlobalAt(GlobalResolutionX - 2, cy);
		else if (gy < 0 && GlobalResolutionY > 1)
			Value = 2.0f * GlobalAt(cx, 0) - GlobalAt(cx, 1);
		else if (gy >= GlobalResolutionY && GlobalResolutionY > 1)
			Value = 2.0f * GlobalAt(cx, GlobalResolutionY - 1) - GlobalAt(cx, GlobalResolutionY - 2);
		else
			Value = GlobalAt(cx, cy);
		return static_cast<uint16>(std::clamp(std::lround(Value), 0L, 65535L));
	};

	// 둘레 한 줄을 더한 (Q+3)^2 개를 만든다. 이웃 조각과 경계 정점을 공유한다.
	PaddedHeights.SetNum(PadVerts * PadVerts);
	for (int32 py = 0; py < PadVerts; ++py)
		for (int32 px = 0; px < PadVerts; ++px)
			PaddedHeights[py * PadVerts + px] = PaddedAt(SectionBaseX + px - 1, SectionBaseY + py - 1);

	BuildRenderData();
}

void ULandscapeComponent::BuildRenderData()
{
	const int32 Q = ComponentSizeQuads;
	const int32 Verts = Q + 1;
	const int32 PadVerts = Verts + 2;
	if (Q <= 0 || PaddedHeights.Num() != PadVerts * PadVerts)
		return;

	// 자기 영역 (Q+1)^2 개는 PaddedHeights의 안쪽이다
	Heights.SetNum(Verts * Verts);
	for (int32 ly = 0; ly < Verts; ++ly)
		for (int32 lx = 0; lx < Verts; ++lx)
			Heights[ly * Verts + lx] = PaddedHeights[(ly + 1) * PadVerts + (lx + 1)];

	auto PaddedHeightAt = [&](int32 lx, int32 ly)
	{
		return ToLocalHeight(PaddedHeights[(ly + 1) * PadVerts + (lx + 1)]);
	};

	TArray<FLandscapeVertex> Vertices;
	Vertices.SetNum(Verts * Verts);

	float MinZ = FLT_MAX;
	float MaxZ = -FLT_MAX;

	for (int32 ly = 0; ly < Verts; ++ly)
	{
		for (int32 lx = 0; lx < Verts; ++lx)
		{
			const uint16 Height = Heights[ly * Verts + lx];
			const float Z = ToLocalHeight(Height);
			MinZ = (std::min)(MinZ, Z);
			MaxZ = (std::max)(MaxZ, Z);

			// 중앙차분: 양옆 이웃의 높이 차 / 두 이웃 사이 거리(2).
			// 이웃은 PaddedHeights에 이미 들어 있다 (지형 가장자리는 외삽값이라 한쪽 차분과 같다).
			const float DzDx = (PaddedHeightAt(lx + 1, ly) - PaddedHeightAt(lx - 1, ly)) * 0.5f;
			const float DzDy = (PaddedHeightAt(lx, ly + 1) - PaddedHeightAt(lx, ly - 1)) * 0.5f;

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

	// 쿼드마다 삼각형 2개. Cross(B - A, C - A)가 +Z를 향하는 순서가 앞면이다 (GeometryGenerator::CreatePlane과 같은 감기).
	TArray<uint32> Indices;
	Indices.Reserve(static_cast<uint32>(Q * Q * 6));
	for (int32 y = 0; y < Q; ++y)
	{
		for (int32 x = 0; x < Q; ++x)
		{
			const uint32 V00 = static_cast<uint32>(y * Verts + x);
			const uint32 V10 = V00 + 1;
			const uint32 V01 = V00 + static_cast<uint32>(Verts);
			const uint32 V11 = V01 + 1;

			Indices.Add(V00);
			Indices.Add(V10);
			Indices.Add(V11);

			Indices.Add(V00);
			Indices.Add(V11);
			Indices.Add(V01);
		}
	}

	LocalBounds = FBox(FVector(0.0f, 0.0f, MinZ), FVector(static_cast<float>(Q), static_cast<float>(Q), MaxZ));

	VertexBuffer = RenderCommand::CreateStaticVertexBuffer(
	    Vertices.GetData(), sizeof(FLandscapeVertex) * static_cast<uint32>(Vertices.Num()), sizeof(FLandscapeVertex));
	IndexBuffer = RenderCommand::CreateStaticIndexBuffer(Indices.GetData(), static_cast<uint32>(Indices.Num()));
	VertexFactory.Init(VertexBuffer.get(), IndexBuffer.get());

	// 프록시가 새 버퍼로 섹션을 다시 만들고, 바뀐 Bounds로 컬링하게 한다
	MarkRenderStateDirty();
	OnTransformDirty();

	// 높이가 바뀌었으니 실행 중인 충돌 바디도 새 높이로 다시 만든다
	if (BodyInstance.IsValidBodyInstance())
		RecreatePhysicsState();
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

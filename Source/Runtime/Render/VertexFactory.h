#pragma once

#include <d3d11.h>
#include <span>
#include "Core/Types.h"
#include "Landscape/LandscapeUVParams.h"

class FVertexBuffer;
class FIndexBuffer;
class FStructuredBuffer;
class FConstantBuffer;

inline constexpr uint32 BoneMatrixBufferSlot = 14; // GpuSkinCommon.hlsli의 t14
inline constexpr uint32 ClothVertexBufferSlot = 15;
inline constexpr uint32 LandscapeUVBufferSlot = 4; // VF_Landscape.hlsli의 b4
inline constexpr uint32 LandscapeSplatSamplerSlot = 1;
inline constexpr uint32 LandscapeHeightBufferSlot = 16; // VF_Landscape.hlsli의 t16
inline constexpr uint32 LandscapeMorphParamsSlot = 6;   // VF_Landscape.hlsli의 b6

enum class EVertexFactoryType : uint8
{
	Local,
	GpuSkin,
	MeshParticle,
	SpriteParticle,
	Trail,
	Landscape,
	Count
};

struct FVertexFactoryTypeInfo
{
	const char* Name;
	const char* Define;
	// 비어 있으면 전용 셰이더가 입력을 직접 정의한다
	std::span<const D3D11_INPUT_ELEMENT_DESC> Elements;
};

const FVertexFactoryTypeInfo& GetVertexFactoryTypeInfo(EVertexFactoryType Type);

// 정점 스트림의 레이아웃과 바인딩을 맡는다. 패스는 정점 타입을 몰라도 된다
class FVertexFactory
{
public:
	virtual ~FVertexFactory() = default;
	virtual EVertexFactoryType GetType() const = 0;
	virtual void Bind() const;

	FIndexBuffer* GetIndexBuffer() const { return IndexBuffer; }
	bool IsValid() const { return VertexBuffer && IndexBuffer; }

protected:
	FVertexBuffer* VertexBuffer = nullptr;
	FIndexBuffer* IndexBuffer = nullptr;
};

class FLocalVertexFactory : public FVertexFactory
{
public:
	void Init(FVertexBuffer* VB, FIndexBuffer* IB)
	{
		VertexBuffer = VB;
		IndexBuffer = IB;
	}
	EVertexFactoryType GetType() const override { return EVertexFactoryType::Local; }
};

class FGpuSkinVertexFactory : public FVertexFactory
{
public:
	void Init(FVertexBuffer* VB, FIndexBuffer* IB, const FStructuredBuffer* Bones)
	{
		VertexBuffer = VB;
		IndexBuffer = IB;
		BoneBuffer = Bones;
	}
	EVertexFactoryType GetType() const override { return EVertexFactoryType::GpuSkin; }
	void Bind() const override;
	void SetClothBuffer(const FStructuredBuffer* Buffer) { ClothBuffer = Buffer; }

private:
	const FStructuredBuffer* BoneBuffer = nullptr;
	const FStructuredBuffer* ClothBuffer = nullptr;
};

class FInstancedVertexFactory : public FVertexFactory
{
public:
	void Init(FVertexBuffer* VB, FIndexBuffer* IB, FVertexBuffer* Instances)
	{
		VertexBuffer = VB;
		IndexBuffer = IB;
		InstanceBuffer = Instances;
	}
	void Bind() const override;

protected:
	FVertexBuffer* InstanceBuffer = nullptr;
};

class FMeshParticleVertexFactory : public FInstancedVertexFactory
{
public:
	EVertexFactoryType GetType() const override { return EVertexFactoryType::MeshParticle; }
};

class FSpriteParticleVertexFactory : public FInstancedVertexFactory
{
public:
	EVertexFactoryType GetType() const override { return EVertexFactoryType::SpriteParticle; }
};

// 랜드스케이프 컴포넌트. FLandscapeVertex를 VF_Landscape.hlsli가 위치·노멀·UV로 펼친다.
// Geomorphing용으로 컴포넌트 높이 버퍼(t16)와 모핑 상수(b6)를 정점 셰이더에 같이 묶는다.
// 두 버퍼는 프록시가 소유하고, 팩토리는 가리키기만 한다.
class FLandscapeVertexFactory : public FVertexFactory
{
public:
	FLandscapeVertexFactory();
	~FLandscapeVertexFactory() override;
	// UV와 Geomorphing 리소스를 함께 준비한다. 실패하면 IsValid()가 false인 상태로 둔다.
	bool Init(FVertexBuffer* VB, FIndexBuffer* IB, const FStructuredBuffer* Heights,
	          FConstantBuffer* MorphParams, const FLandscapeUVParams& Params);
	bool UpdateUVParams(const FLandscapeUVParams& Params);
	const FLandscapeUVParams& GetUVParams() const { return UVParams; }
	void Bind() const override;
	EVertexFactoryType GetType() const override { return EVertexFactoryType::Landscape; }

private:
	FLandscapeUVParams UVParams;
	TUniquePtr<FConstantBuffer> UVConstantBuffer;

	const FStructuredBuffer* HeightBuffer = nullptr;
	FConstantBuffer* MorphParamsBuffer = nullptr;
};

// 빔, 리본 공용. 정점이 이미 월드 좌표이고 인스턴싱하지 않는다
class FTrailVertexFactory : public FVertexFactory
{
public:
	void Init(FVertexBuffer* VB, FIndexBuffer* IB)
	{
		VertexBuffer = VB;
		IndexBuffer = IB;
	}
	EVertexFactoryType GetType() const override { return EVertexFactoryType::Trail; }
};

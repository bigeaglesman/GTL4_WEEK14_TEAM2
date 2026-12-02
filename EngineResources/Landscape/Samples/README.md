# Landscape sample data

외부 리소스 없이 수식으로 만든 임포트·블렌딩 검증용 데이터다.

에디터의 **Landscape → 관리 → 신규 → 파일에서 임포트 → 검증용 샘플 사용**을 누른 뒤 **임포트**한다.
프리셋은 섹션 64쿼드, 컴포넌트별 섹션 1개, 컴포넌트 8×8개로 설정한다.

`Preview.png`는 높이·색상·재질 분포와 추가 검증 마스크의 기대 결과를 보여 주는 CPU 데이터 미리보기다.
엔진 실행 화면 캡처가 아니며, 법선 조명은 실제 에디터의 Lambert/Phong 모드에서 확인한다.

| 파일 | 형식 | 의미 |
|---|---|---|
| `Heightmap.png` | 513×513, grayscale 16bit | 높이 원본. 로컬 Z = (값 - 32768) / 128 |
| `SplatMap.png` | 256×256, RGBA 8bit | R=Grass, G=Dirt, B=Rock, A=Sand |
| `*_Albedo.png` 4장 | 128×128, RGBA 8bit | 반복 가능한 sRGB 색상 데이터 |
| `*_Normal.png` 4장 | 128×128, RGBA 8bit | 반복 가능한 선형 탄젠트 공간 노멀맵 |
| `Grass/Dirt/Rock/Sand.mat` | 머티리얼 에셋 4개 | 각 레이어의 albedo/normal을 참조하는 Surface/Opaque 머티리얼 |

이미지의 열 증가 방향은 지형 로컬 +X, 행 증가 방향은 로컬 +Y이다. 상하 반전을 추가하지 않는다.
SplatMap은 네 모서리의 단일 재질 영역과 중앙의 혼합 영역을 포함하며 모든 픽셀의 RGBA 합은 정확히 255다.
알파를 투명도로 처리하거나 premultiply하지 않는다. SplatMap과 하이트맵은 같은 지형 범위를 나타낸다.

일반 PNG 로더는 albedo도 `R8G8B8A8_UNORM`으로 올린다. 지형 레이어 셰이더에서 sRGB를 선형 색상으로 변환한다.
`_SRGB` DDS는 하드웨어 변환 결과를 사용하고 HDR albedo는 선형 데이터로 취급한다.
normal과 SplatMap에는 감마 변환을 적용하지 않는다.
샘플 normal의 Y 반전 설정은 `false`다.

1번 구현은 파일 검증, 텍스처 로드, 전체 높이·텍스처 참조 보관과 청크 생성까지 연결한다.
2번 구현은 월드 XY 기반 Tiling UV와 전체 격자 기반 Splat UV를 계산해 픽셀 셰이더로 전달한다.
3번 구현은 4레이어 텍스처 바인딩, 가중치 정규화, 선형 albedo 블렌딩과 노멀 블렌딩·TBN 변환을 연결한다.
씬에는 청크별 높이·공통 머티리얼·Splat 기준 해상도와 액터의 타일링 설정을 저장한다.
SplatMap, 레이어별 albedo/normal 에셋 경로, BaseColor, normal Y 반전 설정은 액터에 한 번 저장한다.
씬 로드·PIE·액터 복제 시 청크에서 전체 높이를 복원하고 텍스처를 로드해 공유 GPU 재질 리소스를 다시 만든다.
텍스처 원본 파일은 저장된 경로에 있어야 하지만, 하이트맵 원본 파일은 재로드에 필요하지 않다.
레이어 정보가 없는 이전 씬은 공통/기본 머티리얼로 로드한다. 이전 씬의 4레이어 재질은 다시 임포트한 뒤 저장해야 한다.

임포트 시 파일 누락, 8bit 높이 PNG, 채널이 잘못된 SplatMap, sRGB normal DDS 등은 오류로 처리한다.
하이트맵과 청크 구성의 전체 해상도가 달라도 임포트할 수 있다. 부족한 행·열은 원본 가장자리 높이로 채우고,
초과하는 행·열은 잘라낸다. 미리보기와 실제 지형에 같은 규칙을 적용하며, RAW 파일 크기는 원본 해상도로 검사한다.
Splat UV도 원본 하이트맵 해상도를 기준으로 계산한다. 확장 영역은 Clamp 샘플러로 가장자리 재질을 연장하고,
축소 시에는 높이와 같은 영역만 사용한다. SplatMap 이미지의 픽셀 해상도는 하이트맵과 달라도 된다.
검증 실패 시 액터를 생성하지 않으며 기존 지형은 유지한다.

샘플을 다시 생성하려면 저장소 루트에서 다음 명령을 실행한다. Node.js 내장 모듈만 사용하며 엔진을 빌드하지 않는다.

```powershell
node Setup/Samples/GenerateLandscapeSamples.cjs
```

새 C++ 파일은 기존 Premake의 `Source/Runtime/**.cpp`, `Source/Editor/**.cpp` 규칙에 포함된다.
이미 생성된 Visual Studio 프로젝트에는 프로젝트 파일 재생성이 필요하다.

## UV 설정

임포트 화면의 **재질 반복 크기 (XY)**는 텍스처 한 번이 차지하는 월드 크기이며 기본값은 `(1000, 1000)`이다.
**재질 UV 오프셋**은 UV 단위이며 기본값은 `(0, 0)`이다. SplatMap 분포는 이 설정의 영향을 받지 않는다.
설정은 이후 생성할 지형에 적용한다. 이미 생성한 지형은 C++에서 `ALandscape::SetUVSettings(Size, Offset)`으로 변경할 수 있다.
잘못된 값은 거부하고 기존 설정을 유지한다. 변경 시 청크의 정점 버퍼 대신 UV 상수 버퍼만 갱신한다.

저장·복원 확인: 레이어별 색상과 normal Y 반전, 기본값과 다른 반복 크기·UV 오프셋을 설정한 뒤 씬을 저장한다.
엔진을 재시작해 같은 씬을 열고 재질 분포와 반복 크기를 비교한다. 513×513 하이트맵을 577×257 지형으로
확장·잘라내기한 경우에도 Splat 경계가 유지되는지 확인하고, 재저장·재로드와 PIE·액터 복제도 확인한다.

```text
Tiling UV = WorldPosition.xy / TileWorldSize + TilingOffset
Splat UV  = (LocalGrid.xy + SectionBase.xy) / (HeightmapResolution.xy - 1)
```

현재 `FVFIntermediates::UV`와 `UberLit::VS_OUT::UV`가 Tiling UV이고, 지형 변형의 `SplatUV`가 전체 지형 분포 좌표다.
UV 상수는 `b4`, 반복 샘플러는 `s0`의 LinearWrap, SplatMap 샘플러는 `s1`의 LinearClamp를 사용한다.
일반 머티리얼의 UV 스크롤은 지형에 적용하지 않는다. SplatMap은 `SplatUV`와 `LandscapeSplatSampler`로 조회한다.

513×513 높이맵의 X=64 청크 경계는 양쪽 모두 Splat U=0.125, 중앙 X=256은 0.5, 끝 X=512는 1이다.
LOD에서 기존 정점 좌표를 유지하면 UV 계산도 동일하다. 월드 기반 Tiling UV에는 `frac`를 적용하지 않는다.
지형을 이동하면 재질 패턴은 월드 기준으로 달라지고 SplatMap 분포는 지형에 붙어서 유지된다.

4레이어 노멀맵은 픽셀 위치와 실제 Tiling UV의 미분으로 TBN을 복원한다. UV가 퇴화하면 기하 노멀을 사용한다.
렌더링 확인 시 SplatUV를 RG 색으로, Tiling UV를 체크무늬로 출력하여 경계·이동·타일 크기 변경을 확인한다.

## 4레이어 렌더링

SplatMap은 선택 사항이다. 임포트 패널에서 경로를 비우거나 옆의 **X** 버튼을 누르면 아래 규칙을 사용한다.

| SplatMap | 머티리얼 | 생성 결과 |
|---|---|---|
| 없음 | 지정 | 선택한 단일 머티리얼로 지형 전체를 렌더링 |
| 없음 | 미지정 | 엔진의 `DefaultMaterial`로 렌더링 |
| 지정 | 지정 또는 미지정 | RGBA 가중치로 4개 레이어를 혼합. 미지정이면 기본 머티리얼의 속성 사용 |

SplatMap이 없으면 레이어 입력을 숨기고 레이어 머티리얼도 사용하지 않는다.
높이맵과 청크 구성 검증은 그대로 수행한다. SplatMap을 지정한 경우에는 정상적인 RGBA PNG와 레이어별 Surface/Opaque 머티리얼을 사용하며,
잘못된 파일 경로를 입력하면 오류로 처리한다. 경로가 비어 있을 때만 단일 머티리얼 모드로 생성한다.

레이어 입력은 텍스처 경로 대신 머티리얼 선택 슬롯이다. R/G/B/A에 머티리얼 에셋을 선택하거나 드래그한다.
미지정 레이어는 `DefaultMaterial`을 사용한다. 선택한 머티리얼에서 Albedo(t0), Normal(t1), BaseColor, Normal Y 반전을 읽는다.
Albedo가 없으면 흰 텍스처, Normal이 없으면 평면 노멀을 사용하므로 텍스처 없는 단색 머티리얼도 사용할 수 있다.
준비되지 않은 텍스처와 sRGB 노멀은 오류로 처리한다. BaseColor는 선형 공간에서 레이어별로 곱한 뒤 가중합한다.
레이어의 셰이더 자체를 각각 실행하지는 않는다. UV는 지형의 공통 월드 타일링을 사용하며,
조명 모델, SpecularColor, Shininess, 샘플러 및 최종 색상 배율은 하단의 **공통 조명 머티리얼**을 사용한다.
레이어별 UVScrollSpeed와 ShadingModel은 적용하지 않는다. 레이어 속성은 임포트 시 복사되므로 변경 후 다시 임포트한다.

프리셋은 네 샘플 `.mat`를 선택한다. 임포트하면 텍스처 9장과 레이어 상수를 지형 전체가 공유하며 청크는 같은 리소스를 참조한다.
4레이어 모드에서는 머티리얼을 비워서 기본 머티리얼을 사용하거나 Surface/Opaque 머티리얼을 선택한다.
이 모드에서 다른 도메인·블렌드 모드는 임포트 오류로 표시한다. 선택한 머티리얼의 BaseColor와 조명 속성은 유지하고 텍스처는 샘플 데이터의 4개 레이어를 사용한다.

| 슬롯 | 지형 리소스 |
|---|---|
| PS t0~t3 | Grass/Dirt/Rock/Sand albedo |
| PS t4~t7 | Grass/Dirt/Rock/Sand normal |
| PS t16 | RGBA SplatMap |
| PS b5 | 레이어별 sRGB 변환 여부, 노멀 인코딩, Y 반전, BaseColor 4개 (112바이트) |

기존 Forward 조명의 t8~t15 영역을 보존한다. 텍스처 바인딩은 슬롯과 셰이더 단계별로 정리한다.
레이어 데이터가 없는 기존 지형은 비활성 상수와 기존 t0/t1 단일 재질 경로를 사용한다.

가중치 합이 0이면 Grass를 선택한다. 각 노멀을 디코딩·정규화하고 가중합을 정규화한 뒤 TBN으로 월드 공간에 옮긴다.
RGB normal, BC5_UNORM, BC5_SNORM과 레이어별 Y 반전을 지원한다. 혼합 노멀이 퇴화하면 (0,0,1)을 사용한다.
SplatMap A는 Sand의 가중치이며 표면 투명도에 사용하지 않는다.

Unlit에서 순수 재질 4영역과 혼합 영역의 색을 확인한다. 노멀맵 조명 효과는 Lambert 또는 Phong에서 확인한다.
Gouraud는 기존 정점 조명을 유지한다. World Normal 보기도 4레이어 노멀·TBN 계산을 사용한다.
회전·음수 스케일·비균일 스케일을 적용한 지형에서도 UV 방향에 맞는 노멀을 확인한다.

## 추가 검증 파일

먼저 **검증용 샘플 사용**을 누른 뒤 아래 파일 경로만 바꾸고 임포트한다. 기본 프리셋은 기존 10장을 사용한다.
추가 파일도 `Engine/Landscape/Samples/` 경로에서 선택할 수 있다. 조건을 바꿔 확인할 때는 이전 지형과 겹치지 않게 배치한다.

| 파일 | 변경할 항목 | 기대 결과 |
|---|---|---|
| `SplatMap_PureLayers.png` | SplatMap | 왼쪽부터 풀·흙·바위·모래가 동일한 폭의 네 세로 띠로 표시 |
| `SplatMap_Zero.png` | SplatMap | RGBA가 모두 0이므로 지형 전체에 기본 레이어인 풀 표시 |
| `SplatMap_Unnormalized.png` | SplatMap | 합이 다른 가중치를 정규화한 네 세로 띠 표시 |
| `Heightmap_Flat.png` | 하이트맵 | 모든 값이 32768인 513×513 16bit PNG. 지형 로컬 높이가 모두 0 |
| `Normal_Flat.png` | 선택한 네 레이어 머티리얼의 Normal 모두 | `(128,128,255)` 노멀. 재질의 요철을 제거하고 지형 자체 노멀과 비교 |
| `Heightmap.r16` | 하이트맵 | 기본 PNG와 정확히 동일한 높이 배열. RAW 로딩 경로 확인 |

`SplatMap_Unnormalized.png`의 띠별 값은 다음과 같다. 실제 RGBA 바이트를 그대로 적었다.

| 왼쪽부터 | 원본 RGBA | 정규화 후 비율 |
|---|---|---|
| 1 | `(64,0,0,0)` | 풀 100% |
| 2 | `(64,64,0,0)` | 풀 50%, 흙 50% |
| 3 | `(0,0,64,128)` | 바위 1/3, 모래 2/3 |
| 4 | `(64,64,64,64)` | 네 재질 각각 25% |

평면 노멀은 8bit UNORM의 양자화 오차를 허용해서 비교한다. Normal Y 반전은 기본값 `false`로 둔다.
RAW 파일은 헤더 없는 16bit little-endian이며 513×513, 526338바이트다. RAW 해상도 후보에서 513×513을 선택한다.
샘플의 원본 SplatMap을 이미지 뷰어로 열면 A 채널 때문에 투명하게 보일 수 있다. 재질 가중치로 해석한 결과는 `Preview.png`에서 확인한다.

## 지형 디버그 표시

뷰포트의 **Show** 메뉴에서 Developer 항목의 아래 토글을 사용한다. 두 토글의 기본값은 꺼짐이다.

| 토글 | 표시 |
|---|---|
| Terrain Wireframe Overlay | 기존 지형 위에 흰색 삼각형 경계선을 덧그림 |
| Terrain LOD Colors | 지형 위에 반투명 LOD 색상을 덧그림. 0=초록, 1=파랑, 2=노랑, 3=빨강 |

현재 거리 기반 LOD 선택과 인덱스 버퍼 교체는 구현되어 있지 않다. `ULandscapeComponent::GetLODLevel()`은 0을 반환하므로 모든 청크가 LOD 0(초록)이다.
이후 실제 선택값을 RenderPacket과 DrawBatch의 `LandscapeLOD`로 전달하면 동일한 표시 경로를 사용할 수 있다. 뷰마다 LOD를 다르게 선택한다면 패킷을 생성할 때 해당 뷰의 선택값을 넣어야 한다.

오버레이는 후처리 뒤에 그리며, 기존 깊이를 검사하고 깊이에는 쓰지 않는다. 래스터라이저의 depth bias로 표면과 겹치는 깜빡임을 줄인다.
전체 Wireframe 뷰에서는 흰색 와이어 추가 패스를 생략하고, LOD 색상도 선으로 표시한다.
World Normal, Scene Depth, Light Culling, Cascade, DOF 시각화에서는 지형 오버레이를 생략한다.

**Show → Viewport Stats → Terrain** 또는 콘솔 `stat terrain`으로 통계를 토글한다. `stat landscape`도 같은 명령이다.

- Chunks drawn / total: 현재 뷰의 기본 화면 패스에서 그린 고유 청크 수 / 씬에 등록된 전체 청크 수.
- In view (shown): 프러스텀 컬링과 표시 여부 검사를 통과한 청크 수. 렌더 리소스가 준비되지 않았다면 실제 그린 수와 다를 수 있다.
- Base / LOD overlay / Wire overlay draws: 기본 화면 패스와 두 디버그 패스의 드로우 콜을 각각 표시한다. Depth prepass와 Shadow 드로우는 제외한다.
- View draws: 위 세 드로우 콜의 합. Base triangles는 기본 화면 패스의 삼각형 수이며 추가 오버레이 삼각형은 포함하지 않는다.
- LOD 0/1/2/3 chunks: 실제 그린 고유 청크를 LOD별로 집계한다. 여러 섹션이나 오버레이 때문에 청크 수를 중복 집계하지 않는다.

통계는 뷰마다 매 프레임 초기화되고, 씬의 전체 청크 수는 등록·해제·레벨 정리 시 갱신된다.
기본 샘플에서 64청크가 모두 보이면 Base draws=64가 예상된다. 두 오버레이를 켜면 LOD draws=64, Wire draws=64, View draws=192이지만 Chunks drawn은 64로 유지되어야 한다.
카메라를 돌려 일부 청크가 프러스텀 밖으로 나가면 drawn과 in view는 감소하고 total은 유지되는지 확인한다.

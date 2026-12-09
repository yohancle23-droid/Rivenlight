#include "DamageFloaterSubsystem.h"

#include "Blueprint/WidgetLayoutLibrary.h"
#include "Engine/Texture2D.h"
#include "ImageUtils.h"
#include "Styling/SlateBrush.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "HAL/PlatformTime.h"
#include "Math/RandomStream.h"
#include "Misc/App.h"
#include "HAL/PlatformMisc.h"
#include "Misc/Paths.h"
#include "Rendering/DrawElements.h"
#include "Styling/CoreStyle.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Rendering/SlateRenderer.h"
#include "Widgets/Layout/SConstraintCanvas.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SLeafWidget.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"
#include "TableValueLibrary.h"

namespace DamageFloater
{
	// 극한 회피 푸른 이펙트(십자 섬광, 전기, 고리)의 빛 번짐 세기. 표 PERFECT_DODGE_FX_GLOW (1=기존, 클수록 환하고 두껍게 번짐)
	// 슬레이트 위젯은 1을 넘는 밝기를 못 그리므로, 흐린 겹을 여러 장 쌓아서 빛나 보이게 한다
	static float FxGlow()
	{
		return FMath::Clamp(UTableValueLibrary::GetTuning(TEXT("PERFECT_DODGE_FX_GLOW"), 2.f), 0.5f, 6.f);
	}

	// 값은 화면 단위(DPI 적용 뒤 픽셀)
	// 약공격 간격(약 1.1초)보다 길어야 앞 숫자가 남아 있을 때 다음 숫자가 떠서 쌓인다
	constexpr float NormalLife = 1.4f;
	constexpr float CriticalLife = 1.7f;
	constexpr float NormalRise = 55.f;
	constexpr float CriticalRise = 80.f;
	constexpr int32 NormalFontSize = 28;
	constexpr int32 CriticalFontSize = 46;
	constexpr int32 CriticalLabelSize = 16;

	// 연타 쌓기: 이 거리(cm) 안에서 새 숫자가 뜨면 앞 숫자를 위로 민다
	constexpr float StackRadiusCm = 200.f;
	constexpr float StackStepNormal = 42.f;
	constexpr float StackStepCritical = 60.f;

	const FLinearColor NormalColor(1.f, 1.f, 1.f, 1.f);
	const FLinearColor CriticalColor(1.f, 0.55f, 0.05f, 1.f);

	// 치명타 뒤 폭발 모양: 바깥 짙은 붉은색, 안쪽 주황
	const FLinearColor BurstOuterColor(0.45f, 0.05f, 0.02f, 0.9f);
	const FLinearColor BurstInnerColor(0.95f, 0.32f, 0.03f, 0.75f);

	FSlateFontInfo MakeFont(int32 Size, int32 Outline)
	{
		// 엔진에 들어 있는 글꼴 파일을 바로 쓴다 (따로 에셋을 넣지 않아도 됨)
		FSlateFontInfo Font(FPaths::EngineContentDir() / TEXT("Slate/Fonts/Roboto-BlackItalic.ttf"), Size);
		Font.OutlineSettings.OutlineSize = Outline;
		Font.OutlineSettings.OutlineColor = FLinearColor(0.f, 0.f, 0.f, 0.85f);
		return Font;
	}
}

// 뾰족한 별(폭발) 모양을 코드로 채워 그리는 위젯. 그림 파일 없이 삼각형을 이어 붙여 그린다
class SDamageBurst : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SDamageBurst)
		: _Color(FLinearColor::White)
		, _Size(FVector2D(180.0, 90.0))
		, _Seed(0)
		, _InnerRatio(0.5f)
		, _Spikes(14)
	{}
		SLATE_ARGUMENT(FLinearColor, Color)
		SLATE_ARGUMENT(FVector2D, Size)
		SLATE_ARGUMENT(int32, Seed)
		SLATE_ARGUMENT(float, InnerRatio)
		SLATE_ARGUMENT(int32, Spikes)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs)
	{
		Color = InArgs._Color;
		Size = InArgs._Size;

		// 가시 길이를 조금씩 다르게 해서 손으로 그린 듯 불규칙하게
		FRandomStream Rand(InArgs._Seed);
		const int32 Spikes = FMath::Max(InArgs._Spikes, 5);
		const float StartAngle = Rand.FRandRange(0.f, 2.f * PI);
		for (int32 i = 0; i < Spikes * 2; ++i)
		{
			const bool bOuter = (i % 2) == 0;
			const float Angle = StartAngle + (PI * i) / Spikes;
			const float R = bOuter ? Rand.FRandRange(0.72f, 1.f) : InArgs._InnerRatio * Rand.FRandRange(0.85f, 1.1f);
			Points.Add(FVector2f(FMath::Cos(Angle) * R, FMath::Sin(Angle) * R));
		}
	}

	virtual FVector2D ComputeDesiredSize(float) const override
	{
		return Size;
	}

	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
		FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override
	{
		const FSlateBrush* White = FCoreStyle::Get().GetBrush("GenericWhiteBox");
		const FSlateResourceHandle Handle = White->GetRenderingResource();
		FVector2f UV(0.5f, 0.5f);
		if (const FSlateShaderResourceProxy* Proxy = Handle.GetResourceProxy())
		{
			UV = Proxy->StartUV + Proxy->SizeUV * 0.5f;
		}

		const FSlateRenderTransform& Xf = AllottedGeometry.GetAccumulatedRenderTransform();
		const FVector2f LocalSize = FVector2f(AllottedGeometry.GetLocalSize());
		const FVector2f Center = LocalSize * 0.5f;
		const FVector2f Radius = LocalSize * 0.5f;
		const FColor VertColor = (Color * InWidgetStyle.GetColorAndOpacityTint()).ToFColor(true);

		TArray<FSlateVertex> Verts;
		TArray<SlateIndex> Indexes;
		Verts.Reserve(Points.Num() + 1);
		Verts.Add(FSlateVertex::Make(Xf, Center, UV, UV, VertColor));
		for (const FVector2f& P : Points)
		{
			Verts.Add(FSlateVertex::Make(Xf, Center + P * Radius, UV, UV, VertColor));
		}
		for (int32 i = 1; i <= Points.Num(); ++i)
		{
			Indexes.Add(0);
			Indexes.Add(i);
			Indexes.Add(i == Points.Num() ? 1 : i + 1);
		}
		FSlateDrawElement::MakeCustomVerts(OutDrawElements, LayerId, Handle, Verts, Indexes, nullptr, 0, 0);
		return LayerId;
	}

private:
	FLinearColor Color;
	FVector2D Size;
	TArray<FVector2f> Points; // -1~1 범위, 가시 끝과 골이 번갈아
};

// 화면을 가로지르는 십자 섬광 (T-39 보스 공격 전조). 가운데가 가장 밝고 끝과 가장자리로 갈수록 투명해진다
class SCrossFlare : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SCrossFlare)
		: _Color(FLinearColor::Red)
		, _Size(FVector2D(1400.0, 700.0))
	{}
		SLATE_ARGUMENT(FLinearColor, Color)
		SLATE_ARGUMENT(FVector2D, Size)
		SLATE_ARGUMENT(bool, HorizontalOnly)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs)
	{
		Color = InArgs._Color;
		Size = InArgs._Size;
		bHorizontalOnly = InArgs._HorizontalOnly;
	}

	virtual FVector2D ComputeDesiredSize(float) const override
	{
		return Size;
	}

	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
		FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override
	{
		const FSlateBrush* White = FCoreStyle::Get().GetBrush("GenericWhiteBox");
		const FSlateResourceHandle Handle = White->GetRenderingResource();
		FVector2f UV(0.5f, 0.5f);
		if (const FSlateShaderResourceProxy* Proxy = Handle.GetResourceProxy())
		{
			UV = Proxy->StartUV + Proxy->SizeUV * 0.5f;
		}

		const FSlateRenderTransform& Xf = AllottedGeometry.GetAccumulatedRenderTransform();
		const FVector2f Local = FVector2f(AllottedGeometry.GetLocalSize());
		const FVector2f Center = Local * 0.5f;
		const FLinearColor Tint = InWidgetStyle.GetColorAndOpacityTint();

		TArray<FSlateVertex> Verts;
		TArray<SlateIndex> Indexes;

		// 한 줄 = 가운데에서 네 방향으로 퍼지는 사각형 4개. 가운데 꼭짓점만 색이 있고 나머지는 투명
		auto AddLine = [&](FVector2f Along, float HalfLength, float HalfThick, const FLinearColor& C)
		{
			const FVector2f Across(-Along.Y, Along.X);
			const FColor Solid = (C * Tint).ToFColor(true);
			FLinearColor ClearLin = C * Tint;
			ClearLin.A = 0.f;
			const FColor Clear = ClearLin.ToFColor(true);
			for (int32 sa = -1; sa <= 1; sa += 2)
			{
				for (int32 sb = -1; sb <= 1; sb += 2)
				{
					const SlateIndex Base = SlateIndex(Verts.Num());
					Verts.Add(FSlateVertex::Make(Xf, Center, UV, UV, Solid));
					Verts.Add(FSlateVertex::Make(Xf, Center + Along * (sa * HalfLength), UV, UV, Clear));
					Verts.Add(FSlateVertex::Make(Xf, Center + Along * (sa * HalfLength) + Across * (sb * HalfThick), UV, UV, Clear));
					Verts.Add(FSlateVertex::Make(Xf, Center + Across * (sb * HalfThick), UV, UV, Clear));
					Indexes.Append({ Base, SlateIndex(Base + 1), SlateIndex(Base + 2), Base, SlateIndex(Base + 2), SlateIndex(Base + 3) });
				}
			}
		};

		const float G = DamageFloater::FxGlow();
		FLinearColor Halo = Color;
		Halo.A = FMath::Clamp(0.14f * G, 0.f, 0.6f);
		FLinearColor Glow = Color;
		Glow.A = FMath::Clamp(0.55f + 0.1f * (G - 1.f), 0.f, 1.f);
		FLinearColor Core = FMath::Lerp(Color, FLinearColor::White, FMath::Clamp(0.35f + 0.2f * (G - 1.f), 0.f, 0.9f));
		Core.A = 1.f;
		const FLinearColor Hot = FLinearColor(1.f, 1.f, 1.f, 1.f);

		// 가로선은 길게, 세로선은 짧게. 가장 바깥의 흐린 번짐 + 번짐 + 가운데 밝은 심 + 흰 속심
		AddLine(FVector2f(1.f, 0.f), Local.X * 0.5f, 30.f * G, Halo);
		AddLine(FVector2f(1.f, 0.f), Local.X * 0.5f, 14.f * G, Glow);
		AddLine(FVector2f(1.f, 0.f), Local.X * 0.5f, 2.5f * FMath::Max(G, 1.f), Core);
		AddLine(FVector2f(1.f, 0.f), Local.X * 0.35f, 1.2f * FMath::Max(G, 1.f), Hot);
		if (!bHorizontalOnly)
		{
			AddLine(FVector2f(0.f, 1.f), Local.Y * 0.5f, 26.f * G, Halo);
			AddLine(FVector2f(0.f, 1.f), Local.Y * 0.5f, 12.f * G, Glow);
			AddLine(FVector2f(0.f, 1.f), Local.Y * 0.5f, 2.f * FMath::Max(G, 1.f), Core);
			// 가운데 빛 덩어리
			AddLine(FVector2f(1.f, 0.f), 70.f * G, 70.f * G, Halo);
			AddLine(FVector2f(1.f, 0.f), 40.f * G, 40.f * G, Glow);
		}

		FSlateDrawElement::MakeCustomVerts(OutDrawElements, LayerId, Handle, Verts, Indexes, nullptr, 0, 0);
		return LayerId;
	}

private:
	FLinearColor Color;
	FVector2D Size;
	bool bHorizontalOnly = false;
};

// 바닥에 누운 것처럼 납작한 고리 (T-39 극한 회피). 크기는 떠 있는 동안 커지고(PopFrom), 두께는 바깥이 진하고 안쪽이 투명
class SGroundRing : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SGroundRing) : _Color(FLinearColor::White), _Size(FVector2D(360.0, 120.0)), _InnerRatio(0.72f) {}
		SLATE_ARGUMENT(FLinearColor, Color)
		SLATE_ARGUMENT(FVector2D, Size)
		SLATE_ARGUMENT(float, InnerRatio)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs)
	{
		Color = InArgs._Color;
		Size = InArgs._Size;
		InnerRatioValue = InArgs._InnerRatio;
	}

	virtual FVector2D ComputeDesiredSize(float) const override
	{
		return Size;
	}

	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
		FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override
	{
		const FSlateBrush* White = FCoreStyle::Get().GetBrush("GenericWhiteBox");
		const FSlateResourceHandle Handle = White->GetRenderingResource();
		FVector2f UV(0.5f, 0.5f);
		if (const FSlateShaderResourceProxy* Proxy = Handle.GetResourceProxy())
		{
			UV = Proxy->StartUV + Proxy->SizeUV * 0.5f;
		}
		const FSlateRenderTransform& Xf = AllottedGeometry.GetAccumulatedRenderTransform();
		const FVector2f Local = FVector2f(AllottedGeometry.GetLocalSize());
		const FVector2f Center = Local * 0.5f;
		const FVector2f Radius = Local * 0.5f;
		const FLinearColor Tint = InWidgetStyle.GetColorAndOpacityTint();

		FLinearColor OuterLin = Color * Tint;
		FLinearColor InnerLin = OuterLin;
		InnerLin.A = 0.f;
		const FColor Outer = OuterLin.ToFColor(true);
		const FColor Inner = InnerLin.ToFColor(true);
		FLinearColor EdgeLin = OuterLin;
		EdgeLin.A = 0.f;
		const FColor Edge = EdgeLin.ToFColor(true);

		constexpr int32 Segs = 48;
		const float InnerR = InnerRatioValue;                       // 안쪽 테두리 (투명)
		const float MidR = FMath::Lerp(InnerRatioValue, 1.f, 0.75f); // 가장 진한 곳
		TArray<FSlateVertex> Verts;
		TArray<SlateIndex> Indexes;
		for (int32 i = 0; i <= Segs; ++i)
		{
			const float A = 2.f * PI * i / Segs;
			const FVector2f D(FMath::Cos(A) * Radius.X, FMath::Sin(A) * Radius.Y);
			Verts.Add(FSlateVertex::Make(Xf, Center + D * InnerR, UV, UV, Inner));
			Verts.Add(FSlateVertex::Make(Xf, Center + D * MidR, UV, UV, Outer));
			Verts.Add(FSlateVertex::Make(Xf, Center + D, UV, UV, Edge));
		}
		for (int32 i = 0; i < Segs; ++i)
		{
			const SlateIndex A0 = SlateIndex(i * 3), B0 = SlateIndex((i + 1) * 3);
			Indexes.Append({ A0, SlateIndex(A0 + 1), SlateIndex(B0 + 1), A0, SlateIndex(B0 + 1), B0 });
			Indexes.Append({ SlateIndex(A0 + 1), SlateIndex(A0 + 2), SlateIndex(B0 + 2), SlateIndex(A0 + 1), SlateIndex(B0 + 2), SlateIndex(B0 + 1) });
		}
		FSlateDrawElement::MakeCustomVerts(OutDrawElements, LayerId, Handle, Verts, Indexes, nullptr, 0, 0);
		return LayerId;
	}

private:
	FLinearColor Color;
	FVector2D Size;
	float InnerRatioValue = 0.72f;
};

// 가운데에서 사방으로 뻗는 들쭉날쭉한 전기 줄기 (T-39). 그릴 때마다 모양을 바꿔서 깜빡이는 전기처럼 보이게 한다
class SLightning : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SLightning) : _Color(FLinearColor::White), _Size(FVector2D(760.0, 560.0)), _Salt(0) {}
		SLATE_ARGUMENT(FLinearColor, Color)
		SLATE_ARGUMENT(FVector2D, Size)
		SLATE_ARGUMENT(int32, Salt)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs)
	{
		Color = InArgs._Color;
		Size = InArgs._Size;
		Salt = InArgs._Salt;
	}

	virtual FVector2D ComputeDesiredSize(float) const override
	{
		return Size;
	}

	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
		FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override
	{
		const FSlateBrush* White = FCoreStyle::Get().GetBrush("GenericWhiteBox");
		const FSlateResourceHandle Handle = White->GetRenderingResource();
		FVector2f UV(0.5f, 0.5f);
		if (const FSlateShaderResourceProxy* Proxy = Handle.GetResourceProxy())
		{
			UV = Proxy->StartUV + Proxy->SizeUV * 0.5f;
		}
		const FSlateRenderTransform& Xf = AllottedGeometry.GetAccumulatedRenderTransform();
		const FVector2f Local = FVector2f(AllottedGeometry.GetLocalSize());
		const FVector2f Center = Local * 0.5f;
		const FLinearColor Tint = InWidgetStyle.GetColorAndOpacityTint();

		// 초당 약 18번 모양을 바꾼다
		FRandomStream Rand(int32(FPlatformTime::Seconds() * 18.0) * 7919 + Salt);

		TArray<FSlateVertex> Verts;
		TArray<SlateIndex> Indexes;
		auto AddSeg = [&](const FVector2f& A, const FVector2f& B, float Half, const FLinearColor& C)
		{
			const FVector2f Dir = (B - A).GetSafeNormal();
			const FVector2f Perp(-Dir.Y, Dir.X);
			const FColor Col = (C * Tint).ToFColor(true);
			const SlateIndex Base = SlateIndex(Verts.Num());
			Verts.Add(FSlateVertex::Make(Xf, A + Perp * Half, UV, UV, Col));
			Verts.Add(FSlateVertex::Make(Xf, A - Perp * Half, UV, UV, Col));
			Verts.Add(FSlateVertex::Make(Xf, B - Perp * Half, UV, UV, Col));
			Verts.Add(FSlateVertex::Make(Xf, B + Perp * Half, UV, UV, Col));
			Indexes.Append({ Base, SlateIndex(Base + 1), SlateIndex(Base + 2), Base, SlateIndex(Base + 2), SlateIndex(Base + 3) });
		};

		const float G = DamageFloater::FxGlow();
		FLinearColor Halo = Color;
		Halo.A = FMath::Clamp(0.12f * G, 0.f, 0.5f);
		FLinearColor Glow = Color;
		Glow.A = FMath::Clamp(0.35f + 0.1f * (G - 1.f), 0.f, 0.9f);
		FLinearColor Core = FMath::Lerp(Color, FLinearColor::White, 0.7f);
		Core.A = 1.f;

		constexpr int32 Bolts = 7;
		constexpr int32 Segs = 8;
		const float MaxLen = FMath::Min(Local.X, Local.Y) * 0.5f;
		for (int32 b = 0; b < Bolts; ++b)
		{
			float Angle = Rand.FRandRange(0.f, 2.f * PI);
			const float Len = MaxLen * Rand.FRandRange(0.45f, 1.f);
			FVector2f P = Center;
			for (int32 s = 0; s < Segs; ++s)
			{
				Angle += Rand.FRandRange(-0.45f, 0.45f);
				const FVector2f Next = P + FVector2f(FMath::Cos(Angle), FMath::Sin(Angle)) * (Len / Segs);
				AddSeg(P, Next, 13.f * G, Halo);
				AddSeg(P, Next, 5.f * G, Glow);
				AddSeg(P, Next, 1.6f * FMath::Max(G * 0.8f, 1.f), Core);
				P = Next;
			}
		}
		FSlateDrawElement::MakeCustomVerts(OutDrawElements, LayerId, Handle, Verts, Indexes, nullptr, 0, 0);
		return LayerId;
	}

private:
	FLinearColor Color;
	FVector2D Size;
	int32 Salt = 0;
};

// 푸른 육각형 방어막 (T-47): 옅게 채운 큰 육각형 + 안쪽 벌집 칸 + 밝은 테두리
class SHexShield : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SHexShield) : _Color(FLinearColor::White) {}
		SLATE_ARGUMENT(FLinearColor, Color)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs)
	{
		Color = InArgs._Color;
	}

	virtual FVector2D ComputeDesiredSize(float) const override
	{
		return FVector2D(380.0, 420.0);
	}

	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
		FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override
	{
		const FSlateBrush* White = FCoreStyle::Get().GetBrush("GenericWhiteBox");
		const FSlateResourceHandle Handle = White->GetRenderingResource();
		FVector2f UV(0.5f, 0.5f);
		if (const FSlateShaderResourceProxy* Proxy = Handle.GetResourceProxy())
		{
			UV = Proxy->StartUV + Proxy->SizeUV * 0.5f;
		}
		const FSlateRenderTransform& Xf = AllottedGeometry.GetAccumulatedRenderTransform();
		const FVector2f Center = FVector2f(AllottedGeometry.GetLocalSize()) * 0.5f;
		const float R = Center.Y * 0.92f;
		const FLinearColor Tint = InWidgetStyle.GetColorAndOpacityTint();

		TArray<FSlateVertex> Verts;
		TArray<SlateIndex> Indexes;
		auto Corner = [](const FVector2f& C, float Radius, int32 i)
		{
			const float A = -PI * 0.5f + i * PI / 3.f; // 위가 뾰족한 육각형
			return C + FVector2f(FMath::Cos(A), FMath::Sin(A)) * Radius;
		};
		auto AddSeg = [&](const FVector2f& A, const FVector2f& B, float Half, const FLinearColor& C)
		{
			const FVector2f Dir = (B - A).GetSafeNormal();
			const FVector2f Perp(-Dir.Y, Dir.X);
			const FColor Col = (C * Tint).ToFColor(true);
			const SlateIndex Base = SlateIndex(Verts.Num());
			Verts.Add(FSlateVertex::Make(Xf, A + Perp * Half, UV, UV, Col));
			Verts.Add(FSlateVertex::Make(Xf, A - Perp * Half, UV, UV, Col));
			Verts.Add(FSlateVertex::Make(Xf, B - Perp * Half, UV, UV, Col));
			Verts.Add(FSlateVertex::Make(Xf, B + Perp * Half, UV, UV, Col));
			Indexes.Append({ Base, SlateIndex(Base + 1), SlateIndex(Base + 2), Base, SlateIndex(Base + 2), SlateIndex(Base + 3) });
		};

		// 옅은 면: 가운데는 거의 투명하고 가장자리로 갈수록 진하게 (캐릭터가 비쳐 보이게)
		FLinearColor Mid = Color;
		Mid.A = 0.04f;
		FLinearColor Edge = Color;
		Edge.A = 0.3f;
		for (int32 i = 0; i < 6; ++i)
		{
			const SlateIndex Base = SlateIndex(Verts.Num());
			Verts.Add(FSlateVertex::Make(Xf, Center, UV, UV, (Mid * Tint).ToFColor(true)));
			Verts.Add(FSlateVertex::Make(Xf, Corner(Center, R, i), UV, UV, (Edge * Tint).ToFColor(true)));
			Verts.Add(FSlateVertex::Make(Xf, Corner(Center, R, i + 1), UV, UV, (Edge * Tint).ToFColor(true)));
			Indexes.Append({ Base, SlateIndex(Base + 1), SlateIndex(Base + 2) });
		}

		// 벌집 칸
		const float Cell = R / 5.f;
		FLinearColor Grid = Color;
		Grid.A = 0.4f;
		for (int32 Row = -4; Row <= 4; ++Row)
		{
			for (int32 Col = -4; Col <= 4; ++Col)
			{
				const FVector2f Offset((Col + ((Row & 1) ? 0.5f : 0.f)) * Cell * 1.732f, Row * Cell * 1.5f);
				if (Offset.Size() > R * 0.72f)
				{
					continue;
				}
				for (int32 i = 0; i < 6; ++i)
				{
					AddSeg(Corner(Center + Offset, Cell, i), Corner(Center + Offset, Cell, i + 1), 1.f, Grid);
				}
			}
		}

		// 테두리: 넓고 옅은 번짐 → 색 → 흰 심
		FLinearColor Halo = Color;
		Halo.A = 0.22f;
		FLinearColor Glow = Color;
		Glow.A = 0.75f;
		FLinearColor Core = FMath::Lerp(Color, FLinearColor::White, 0.75f);
		Core.A = 1.f;
		for (int32 i = 0; i < 6; ++i)
		{
			const FVector2f A = Corner(Center, R, i);
			const FVector2f B = Corner(Center, R, i + 1);
			AddSeg(A, B, 13.f, Halo);
			AddSeg(A, B, 5.f, Glow);
			AddSeg(A, B, 2.f, Core);
		}
		FSlateDrawElement::MakeCustomVerts(OutDrawElements, LayerId, Handle, Verts, Indexes, nullptr, 0, 0);
		return LayerId;
	}

private:
	FLinearColor Color;
};

// 화면 바깥에서 가운데로 몰려 들어오는 흰 속도선 (T-39 그림자 밟기). 그릴 때마다 시간에 맞춰 선이 안쪽으로 움직인다
class SSpeedLines : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SSpeedLines) : _LifeSeconds(0.5f) {}
		SLATE_ARGUMENT(float, LifeSeconds)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs)
	{
		Life = FMath::Max(InArgs._LifeSeconds, 0.05f);
		Start = FPlatformTime::Seconds();
		FRandomStream Rand(FMath::Rand());
		constexpr int32 Count = 70;
		for (int32 i = 0; i < Count; ++i)
		{
			FLine L;
			L.Angle = Rand.FRandRange(0.f, 2.f * PI);
			L.Offset = Rand.FRandRange(0.f, 1.f);     // 선마다 출발 시점을 어긋나게
			L.Length = Rand.FRandRange(0.12f, 0.3f);  // 화면 대각선 반 길이 대비
			L.Width = Rand.FRandRange(1.f, 3.5f);
			L.Alpha = Rand.FRandRange(0.35f, 0.8f);
			L.bDark = (i % 3) == 0;                  // 셋 중 하나는 검은 그림자 줄기 (굵고 길게)
			if (L.bDark)
			{
				L.Width *= 3.f;
				L.Length *= 1.5f;
			}
			Lines.Add(L);
		}
	}

	virtual FVector2D ComputeDesiredSize(float) const override
	{
		return FVector2D(100.0, 100.0);
	}

	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
		FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override
	{
		const FSlateBrush* White = FCoreStyle::Get().GetBrush("GenericWhiteBox");
		const FSlateResourceHandle Handle = White->GetRenderingResource();
		FVector2f UV(0.5f, 0.5f);
		if (const FSlateShaderResourceProxy* Proxy = Handle.GetResourceProxy())
		{
			UV = Proxy->StartUV + Proxy->SizeUV * 0.5f;
		}

		const FSlateRenderTransform& Xf = AllottedGeometry.GetAccumulatedRenderTransform();
		const FVector2f Local = FVector2f(AllottedGeometry.GetLocalSize());
		const FVector2f Center = Local * 0.5f;
		const float HalfDiag = Local.Size() * 0.5f;
		const float Age = float(FPlatformTime::Seconds() - Start) / Life;
		const float Fade = Age < 0.1f ? Age / 0.1f : 1.f - FMath::Clamp((Age - 0.6f) / 0.4f, 0.f, 1.f);
		const float Opacity = InWidgetStyle.GetColorAndOpacityTint().A * FMath::Clamp(Fade, 0.f, 1.f);

		TArray<FSlateVertex> Verts;
		TArray<SlateIndex> Indexes;
		for (const FLine& L : Lines)
		{
			// 바깥(1.1)에서 안쪽(0.35)으로 빠르게 들어온다. 화면 가운데는 비워 둔다
			const float P = FMath::Frac(Age * 2.5f + L.Offset);
			const float Outer = FMath::Lerp(1.1f, 0.35f, P) * HalfDiag;
			const float Inner = FMath::Max(Outer - L.Length * HalfDiag, 0.3f * HalfDiag);
			const FVector2f Dir(FMath::Cos(L.Angle), FMath::Sin(L.Angle));
			const FVector2f Across(-Dir.Y, Dir.X);

			const float V = L.bDark ? 0.02f : 1.f;
			FLinearColor CIn(V, V, V, 0.f);
			FLinearColor COut(V, V, V, L.Alpha * Opacity * (L.bDark ? 0.85f : 1.f));
			const FColor In = CIn.ToFColor(true);
			const FColor Out = COut.ToFColor(true);

			// 바깥 끝이 굵고 진하고, 안쪽 끝은 뾰족하고 투명
			const SlateIndex Base = SlateIndex(Verts.Num());
			Verts.Add(FSlateVertex::Make(Xf, Center + Dir * Inner, UV, UV, In));
			Verts.Add(FSlateVertex::Make(Xf, Center + Dir * Outer + Across * L.Width, UV, UV, Out));
			Verts.Add(FSlateVertex::Make(Xf, Center + Dir * Outer - Across * L.Width, UV, UV, Out));
			Indexes.Append({ Base, SlateIndex(Base + 1), SlateIndex(Base + 2) });
		}
		if (Verts.Num() > 0)
		{
			FSlateDrawElement::MakeCustomVerts(OutDrawElements, LayerId, Handle, Verts, Indexes, nullptr, 0, 0);
		}
		return LayerId;
	}

private:
	struct FLine
	{
		float Angle = 0.f;
		float Offset = 0.f;
		float Length = 0.2f;
		float Width = 2.f;
		float Alpha = 0.5f;
		bool bDark = false;
	};
	TArray<FLine> Lines;
	double Start = 0.0;
	float Life = 0.5f;
};

// 극한 회피 키(Left Shift) 아이콘 (T-39). 항상 화면 오른쪽 아래에 떠 있고, 극한 회피 타이밍에만 밝게 깜빡인다.
// 그림은 사용자가 그려 준 이미지(Content/UI/Icons/Key_LeftShift.png)를 그대로 쓴다.
class SPerfectDodgeKey : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SPerfectDodgeKey) : _Brush(nullptr) {}
		SLATE_ARGUMENT(const FSlateBrush*, Brush)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs)
	{
		Brush = InArgs._Brush;
	}

	// 지금부터 Seconds초 동안 밝게 깜빡인다
	void ActivateFor(float Seconds)
	{
		ActiveStart = FPlatformTime::Seconds();
		ActiveUntil = ActiveStart + FMath::Max(Seconds, 0.1f);
	}

	virtual FVector2D ComputeDesiredSize(float) const override
	{
		return FVector2D(170.0, 190.0);
	}

	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
		FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override
	{
		if (!Brush)
		{
			return LayerId;
		}
		const double Now = FPlatformTime::Seconds();
		// 켜짐 정도 0~1: 0.08초에 켜지고 끝나기 0.12초 전부터 꺼진다
		const float Act = Now < ActiveUntil
			? FMath::Min(FMath::Clamp(float((Now - ActiveStart) / 0.08), 0.f, 1.f), FMath::Clamp(float((ActiveUntil - Now) / 0.12), 0.f, 1.f))
			: 0.f;
		const float Pulse = 0.5f + 0.5f * FMath::Sin(float(Now) * 18.f);

		const FVector2f Local = FVector2f(AllottedGeometry.GetLocalSize());
		const FVector2f IconSize(150.f, 166.f);
		const FVector2f Center(Local.X * 0.5f, Local.Y * 0.5f);

		// 켜졌을 때 아이콘 뒤에 주황 육각 고리가 번진다
		if (Act > 0.01f)
		{
			const FSlateBrush* White = FCoreStyle::Get().GetBrush("GenericWhiteBox");
			const FSlateResourceHandle Handle = White->GetRenderingResource();
			FVector2f UV(0.5f, 0.5f);
			if (const FSlateShaderResourceProxy* Proxy = Handle.GetResourceProxy())
			{
				UV = Proxy->StartUV + Proxy->SizeUV * 0.5f;
			}
			const FSlateRenderTransform& Xf = AllottedGeometry.GetAccumulatedRenderTransform();
			const FVector2f HexCenter(Center.X, Center.Y - 8.f);
			TArray<FSlateVertex> Verts;
			TArray<SlateIndex> Indexes;
			auto Hex = [&](int32 i, float Radius)
			{
				const float A = PI / 3.f * float(i) + PI / 6.f;
				return HexCenter + FVector2f(FMath::Cos(A), FMath::Sin(A)) * Radius;
			};
			auto Add = [&](const FVector2f& P, const FLinearColor& Col)
			{
				Verts.Add(FSlateVertex::Make(Xf, P, UV, UV, Col.ToFColor(true)));
				return SlateIndex(Verts.Num() - 1);
			};
			const float RIn = 50.f + 6.f * Pulse;
			const FLinearColor Inner(1.f, 0.62f, 0.15f, (0.55f + 0.4f * Pulse) * Act);
			const FLinearColor Outer(1.f, 0.55f, 0.1f, 0.f);
			for (int32 i = 0; i < 6; ++i)
			{
				const SlateIndex A = Add(Hex(i, RIn), Inner);
				const SlateIndex B = Add(Hex(i, RIn + 34.f), Outer);
				const SlateIndex D = Add(Hex(i + 1, RIn), Inner);
				const SlateIndex E = Add(Hex(i + 1, RIn + 34.f), Outer);
				Indexes.Append({ A, B, D, D, B, E });
			}
			FSlateDrawElement::MakeCustomVerts(OutDrawElements, LayerId, Handle, Verts, Indexes, nullptr, 0, 0);
		}

		// 아이콘: 평소엔 살짝 어둡게, 켜지면 밝게 + 살짝 커졌다 줄었다
		const float Scale = 1.f + Act * (0.04f + 0.06f * Pulse);
		const FVector2f Offset = Center - IconSize * Scale * 0.5f;
		const float Dim = 0.6f + 0.4f * Act;
		FSlateDrawElement::MakeBox(OutDrawElements, LayerId + 1,
			AllottedGeometry.ToPaintGeometry(IconSize, FSlateLayoutTransform(Scale, Offset)),
			Brush, ESlateDrawEffect::None, FLinearColor(Dim, Dim, Dim, 0.7f + 0.3f * Act));
		return LayerId + 1;
	}

private:
	const FSlateBrush* Brush = nullptr;
	double ActiveStart = 0.0;
	double ActiveUntil = 0.0;
};

// 검은 그림자 연기 (T-39 그림자 밟기). 부드러운 검은 덩이들이 피어오르며 번졌다가 사라진다. 그림 파일 없이 코드로 그린다.
//   bScreenEdges=false: 캐릭터 둘레(위젯 가운데 근처)에 퍼지는 연기
//   bScreenEdges=true : 화면 가장자리에서 안쪽으로 밀려드는 연기 (가운데는 비움)
class SShadowSmoke : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SShadowSmoke) : _LifeSeconds(1.f), _bScreenEdges(false) {}
		SLATE_ARGUMENT(float, LifeSeconds)
		SLATE_ARGUMENT(bool, bScreenEdges)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs)
	{
		Life = FMath::Max(InArgs._LifeSeconds, 0.2f);
		bScreen = InArgs._bScreenEdges;
		Start = FPlatformTime::Seconds();
		FRandomStream Rand(FMath::Rand());
		const int32 Count = bScreen ? 22 : 14;
		for (int32 i = 0; i < Count; ++i)
		{
			FPuff P;
			P.Angle = bScreen ? (2.f * PI * (float(i) + Rand.FRand()) / float(Count)) : Rand.FRandRange(0.f, 2.f * PI);
			P.Dist = bScreen ? Rand.FRandRange(0.5f, 0.72f) : Rand.FRandRange(0.f, 0.32f);
			P.Radius = bScreen ? Rand.FRandRange(0.26f, 0.42f) : Rand.FRandRange(0.16f, 0.3f);
			P.Delay = Rand.FRandRange(0.f, 0.3f);
			P.Peak = bScreen ? Rand.FRandRange(0.55f, 0.85f) : Rand.FRandRange(0.6f, 0.9f);
			P.Drift = FVector2f(Rand.FRandRange(-0.08f, 0.08f), Rand.FRandRange(-0.22f, -0.05f)); // 위로 피어오름
			Puffs.Add(P);
		}

		// 화면 전체: 가운데에서 가장자리로 번지는 검은 연기 줄기 (레퍼런스의 화면을 가르는 어두운 연기 결)
		if (bScreen)
		{
			constexpr int32 StreakCount = 40;
			for (int32 i = 0; i < StreakCount; ++i)
			{
				FStreak S;
				S.Angle = 2.f * PI * (float(i) + Rand.FRand() * 0.9f) / float(StreakCount);
				S.R0 = Rand.FRandRange(0.12f, 0.45f);
				S.R1 = S.R0 + Rand.FRandRange(0.55f, 1.0f);
				S.Width = Rand.FRandRange(0.05f, 0.16f);
				S.Delay = Rand.FRandRange(0.f, 0.3f);
				S.Peak = Rand.FRandRange(0.35f, 0.8f);
				S.Speed = Rand.FRandRange(0.5f, 1.4f);
				S.Wobble = Rand.FRandRange(-0.08f, 0.08f);
				Streaks.Add(S);
			}
		}
	}

	virtual FVector2D ComputeDesiredSize(float) const override
	{
		return FVector2D(640.0, 480.0);
	}

	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
		FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override
	{
		const FSlateBrush* White = FCoreStyle::Get().GetBrush("GenericWhiteBox");
		const FSlateResourceHandle Handle = White->GetRenderingResource();
		FVector2f UV(0.5f, 0.5f);
		if (const FSlateShaderResourceProxy* Proxy = Handle.GetResourceProxy())
		{
			UV = Proxy->StartUV + Proxy->SizeUV * 0.5f;
		}
		const FSlateRenderTransform& Xf = AllottedGeometry.GetAccumulatedRenderTransform();
		const FVector2f Local = FVector2f(AllottedGeometry.GetLocalSize());
		const FVector2f C = Local * 0.5f;
		const float Base = FMath::Min(Local.X, Local.Y);
		const float Age = float(FPlatformTime::Seconds() - Start) / Life;

		TArray<FSlateVertex> Verts;
		TArray<SlateIndex> Indexes;
		constexpr int32 Seg = 20;
		for (const FPuff& P : Puffs)
		{
			const float T = FMath::Clamp((Age - P.Delay) / (1.f - P.Delay), 0.f, 1.f);
			if (T <= 0.f || T >= 1.f)
			{
				continue;
			}
			// 빠르게 피어올랐다가 천천히 걷힌다
			const float Env = T < 0.25f ? T / 0.25f : 1.f - (T - 0.25f) / 0.75f;
			const float Alpha = P.Peak * Env * Env * (3.f - 2.f * Env) * InWidgetStyle.GetColorAndOpacityTint().A;
			const float R = Base * P.Radius * (0.55f + 0.9f * FMath::Sqrt(T));
			FVector2f Pos;
			if (bScreen)
			{
				Pos = C + FVector2f(FMath::Cos(P.Angle) * Local.X, FMath::Sin(P.Angle) * Local.Y) * P.Dist;
				Pos -= (Pos - C).GetSafeNormal() * (T * 0.12f * Base); // 안쪽으로 밀려듦
			}
			else
			{
				Pos = C + FVector2f(FMath::Cos(P.Angle), FMath::Sin(P.Angle)) * (P.Dist * Base) + P.Drift * (T * Base);
			}
			const FColor Center = FLinearColor(0.012f, 0.01f, 0.018f, Alpha).ToFColor(true);
			const FColor Edge = FLinearColor(0.012f, 0.01f, 0.018f, 0.f).ToFColor(true);
			const SlateIndex Mid = SlateIndex(Verts.Num());
			Verts.Add(FSlateVertex::Make(Xf, Pos, UV, UV, Center));
			for (int32 s = 0; s <= Seg; ++s)
			{
				const float A = 2.f * PI * float(s) / float(Seg);
				Verts.Add(FSlateVertex::Make(Xf, Pos + FVector2f(FMath::Cos(A), FMath::Sin(A)) * R, UV, UV, Edge));
			}
			for (int32 s = 0; s < Seg; ++s)
			{
				Indexes.Append({ Mid, SlateIndex(Mid + 1 + s), SlateIndex(Mid + 2 + s) });
			}
		}
		// 연기 줄기: 가운데에서 바깥으로 길게 뻗는 끝이 흐린 띠. 가운데 줄이 진하고 옆으로 갈수록 투명
		if (bScreen)
		{
			const float Diag = Local.Size() * 0.5f;
			for (const FStreak& S : Streaks)
			{
				const float T = FMath::Clamp((Age - S.Delay) / (1.f - S.Delay), 0.f, 1.f);
				if (T <= 0.f || T >= 1.f)
				{
					continue;
				}
				const float Env = T < 0.2f ? T / 0.2f : 1.f - (T - 0.2f) / 0.8f;
				const float A = S.Peak * Env * Env * (3.f - 2.f * Env) * InWidgetStyle.GetColorAndOpacityTint().A;
				const float Ang = S.Angle + S.Wobble * FMath::Sin(T * 7.f + S.Angle * 3.f);
				const FVector2f Dir(FMath::Cos(Ang), FMath::Sin(Ang));
				const FVector2f Perp(-Dir.Y, Dir.X);
				const float Inner = Diag * (S.R0 + 0.3f * T * S.Speed);
				const float Outer = Diag * (S.R1 + 0.35f * T * S.Speed);
				const float W0 = Base * S.Width * 0.12f;
				const float W1 = Base * S.Width * (0.7f + 0.6f * T);
				const float WMid = (W0 + W1) * 0.5f;
				const FVector2f PIn = C + Dir * Inner;
				const FVector2f PMid = C + Dir * (Inner + (Outer - Inner) * 0.35f);
				const FVector2f POut = C + Dir * Outer;
				const FColor Solid = FLinearColor(0.02f, 0.017f, 0.015f, A).ToFColor(true);
				const FColor Soft = FLinearColor(0.02f, 0.017f, 0.015f, A * 0.35f).ToFColor(true);
				const FColor Clear = FLinearColor(0.02f, 0.017f, 0.015f, 0.f).ToFColor(true);
				const SlateIndex B = SlateIndex(Verts.Num());
				Verts.Add(FSlateVertex::Make(Xf, PIn - Perp * W0, UV, UV, Clear));   // B+0
				Verts.Add(FSlateVertex::Make(Xf, PIn, UV, UV, Clear));                // B+1 (시작은 흐리게)
				Verts.Add(FSlateVertex::Make(Xf, PIn + Perp * W0, UV, UV, Clear));   // B+2
				Verts.Add(FSlateVertex::Make(Xf, PMid - Perp * WMid, UV, UV, Clear)); // B+3
				Verts.Add(FSlateVertex::Make(Xf, PMid, UV, UV, Solid));               // B+4 (가장 진한 줄)
				Verts.Add(FSlateVertex::Make(Xf, PMid + Perp * WMid, UV, UV, Clear)); // B+5
				Verts.Add(FSlateVertex::Make(Xf, POut - Perp * W1, UV, UV, Clear));   // B+6
				Verts.Add(FSlateVertex::Make(Xf, POut, UV, UV, Soft));                // B+7
				Verts.Add(FSlateVertex::Make(Xf, POut + Perp * W1, UV, UV, Clear));   // B+8
				for (int32 Row = 0; Row < 2; ++Row)
				{
					const SlateIndex L0 = SlateIndex(B + Row * 3), M0 = SlateIndex(B + Row * 3 + 1), R0i = SlateIndex(B + Row * 3 + 2);
					const SlateIndex L1 = SlateIndex(L0 + 3), M1 = SlateIndex(M0 + 3), R1i = SlateIndex(R0i + 3);
					Indexes.Append({ L0, M0, M1, L0, M1, L1, M0, R0i, R1i, M0, R1i, M1 });
				}
			}
		}

		if (Verts.Num() > 0)
		{
			FSlateDrawElement::MakeCustomVerts(OutDrawElements, LayerId, Handle, Verts, Indexes, nullptr, 0, 0);
		}
		return LayerId;
	}

private:
	struct FPuff
	{
		float Angle = 0.f;
		float Dist = 0.f;
		float Radius = 0.2f;
		float Delay = 0.f;
		float Peak = 0.7f;
		FVector2f Drift = FVector2f::ZeroVector;
	};
	TArray<FPuff> Puffs;
	struct FStreak
	{
		float Angle = 0.f;
		float R0 = 0.2f;
		float R1 = 1.f;
		float Width = 0.1f;
		float Delay = 0.f;
		float Peak = 0.6f;
		float Speed = 1.f;
		float Wobble = 0.f;
	};
	TArray<FStreak> Streaks;
	double Start = 0.0;
	float Life = 1.f;
	bool bScreen = false;
};

bool UDamageFloaterSubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

TStatId UDamageFloaterSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UDamageFloaterSubsystem, STATGROUP_Tickables);
}

bool UDamageFloaterSubsystem::EnsureCanvas()
{
	if (Canvas.IsValid())
	{
		return true;
	}
	UGameViewportClient* Viewport = GetWorld() ? GetWorld()->GetGameViewport() : nullptr;
	if (!Viewport)
	{
		return false;
	}
	SAssignNew(Canvas, SConstraintCanvas);
	Canvas->SetVisibility(EVisibility::HitTestInvisible);
	Viewport->AddViewportWidgetContent(Canvas.ToSharedRef(), 20);
	return true;
}

void UDamageFloaterSubsystem::ShowDamage(FVector WorldLocation, float Damage, bool bCritical)
{
	using namespace DamageFloater;

	if (!EnsureCanvas())
	{
		return;
	}

	// 같은 자리 근처에 떠 있는 숫자들은 위로 밀어 올린다 (연타가 쌓여 보이게)
	const float Step = bCritical ? StackStepCritical : StackStepNormal;
	for (const TSharedPtr<FFloater>& Old : Floaters)
	{
		if (!Old->bNoStack && FVector::DistSquared(Old->WorldLocation, WorldLocation) < FMath::Square(StackRadiusCm))
		{
			Old->StackTarget += Step;
		}
	}

	TSharedPtr<FFloater> F = MakeShared<FFloater>();
	F->WorldLocation = WorldLocation;
	F->StartSeconds = FPlatformTime::Seconds();
	F->LifeSeconds = bCritical ? CriticalLife : NormalLife;
	F->bCritical = bCritical;
	F->Jitter = FVector2D(FMath::FRandRange(-18.f, 18.f), 0.0);
	F->Rise = bCritical ? CriticalRise : NormalRise;
	F->PopFrom = bCritical ? 2.0f : 1.35f;
	F->PopTime = bCritical ? 0.12f : 0.08f;

	const FLinearColor Color = bCritical ? CriticalColor : NormalColor;

	TSharedRef<SVerticalBox> Texts = SNew(SVerticalBox);
	if (bCritical)
	{
		Texts->AddSlot().AutoHeight().HAlign(HAlign_Center)
		[
			SNew(STextBlock)
			.Text(INVTEXT("CRITICAL"))
			.Font(MakeFont(CriticalLabelSize, 2))
			.ColorAndOpacity(Color)
		];
	}
	Texts->AddSlot().AutoHeight().HAlign(HAlign_Center)
	[
		SNew(STextBlock)
		.Text(FText::AsNumber(FMath::RoundToInt(Damage)))
		.Font(MakeFont(bCritical ? CriticalFontSize : NormalFontSize, bCritical ? 3 : 2))
		.ColorAndOpacity(Color)
	];

	TSharedRef<SOverlay> Root = SNew(SOverlay);
	if (bCritical)
	{
		const int32 Seed = FMath::Rand();
		Root->AddSlot().HAlign(HAlign_Center).VAlign(VAlign_Center)
		[
			SNew(SDamageBurst).Color(BurstOuterColor).Size(FVector2D(210.0, 110.0)).Seed(Seed).InnerRatio(0.5f).Spikes(14)
		];
		Root->AddSlot().HAlign(HAlign_Center).VAlign(VAlign_Center)
		[
			SNew(SDamageBurst).Color(BurstInnerColor).Size(FVector2D(150.0, 78.0)).Seed(Seed + 1).InnerRatio(0.6f).Spikes(11)
		];
	}
	Root->AddSlot().HAlign(HAlign_Center).VAlign(VAlign_Center)
	[
		Texts
	];
	Root->SetRenderTransformPivot(FVector2D(0.5f, 0.5f));
	Root->SetVisibility(EVisibility::Collapsed); // 첫 Tick에서 위치를 잡은 뒤 보인다
	F->Widget = Root;

	TWeakPtr<FFloater> Weak = F;
	Canvas->AddSlot()
		.Offset(TAttribute<FMargin>::CreateLambda([Weak]()
		{
			if (TSharedPtr<FFloater> P = Weak.Pin())
			{
				return FMargin(P->Position.X, P->Position.Y, 0.f, 0.f);
			}
			return FMargin(-1000.f, -1000.f, 0.f, 0.f);
		}))
		.Alignment(FVector2D(0.5f, 1.f))
		.AutoSize(true)
		[
			Root
		];

	Floaters.Add(F);
}

// 글자용 한글 글꼴: 이 PC에 설치된 Paperlogy SemiBold를 쓰고, 없으면 엔진에 들어 있는 DroidSansFallback
static FString FindLabelFontPath()
{
	const FString Local = FPlatformMisc::GetEnvironmentVariable(TEXT("LOCALAPPDATA"));
	const FString Paper = Local / TEXT("Microsoft/Windows/Fonts/Paperlogy-6SemiBold.ttf");
	if (FPaths::FileExists(Paper))
	{
		return Paper;
	}
	return FPaths::EngineContentDir() / TEXT("Slate/Fonts/DroidSansFallback.ttf");
}

void UDamageFloaterSubsystem::ShowLabel(FVector WorldLocation, const FString& Text, FLinearColor Color, FLinearColor OutlineColor)
{
	if (!EnsureCanvas())
	{
		return;
	}

	TSharedPtr<FFloater> F = MakeShared<FFloater>();
	F->WorldLocation = WorldLocation;
	F->StartSeconds = FPlatformTime::Seconds();
	F->LifeSeconds = 1.3f;
	F->Rise = 30.f;
	F->PopFrom = 1.8f;
	F->PopTime = 0.1f;

	// Roboto에는 한글이 없어서 한글 글꼴을 따로 쓴다. 테두리에 색을 입혀 빛나는 글자처럼 보이게
	FSlateFontInfo Font(FindLabelFontPath(), 54);
	Font.OutlineSettings.OutlineSize = 4;
	Font.OutlineSettings.OutlineColor = OutlineColor;

	TSharedRef<SWidget> Root = SNew(STextBlock)
		.Text(FText::FromString(Text))
		.Font(Font)
		.ColorAndOpacity(Color);
	Root->SetRenderTransformPivot(FVector2D(0.5f, 0.5f));
	Root->SetVisibility(EVisibility::Collapsed);
	F->Widget = Root;

	TWeakPtr<FFloater> Weak = F;
	Canvas->AddSlot()
		.Offset(TAttribute<FMargin>::CreateLambda([Weak]()
		{
			if (TSharedPtr<FFloater> P = Weak.Pin())
			{
				return FMargin(P->Position.X, P->Position.Y, 0.f, 0.f);
			}
			return FMargin(-1000.f, -1000.f, 0.f, 0.f);
		}))
		.Alignment(FVector2D(0.5f, 1.f))
		.AutoSize(true)
		[
			Root
		];

	Floaters.Add(F);
}

void UDamageFloaterSubsystem::ShowCrossFlare(FVector WorldLocation, FLinearColor Color, float LifeSeconds, bool bHorizontalOnly)
{
	if (!EnsureCanvas())
	{
		return;
	}

	TSharedPtr<FFloater> F = MakeShared<FFloater>();
	F->WorldLocation = WorldLocation;
	F->StartSeconds = FPlatformTime::Seconds();
	F->LifeSeconds = FMath::Max(LifeSeconds, 0.1f);
	F->Rise = 0.f;
	F->PopFrom = 0.25f;   // 작게 시작해서 확 퍼진다
	F->PopTime = 0.2f;
	F->bNoStack = true;

	TSharedRef<SWidget> Root = SNew(SCrossFlare).Color(Color).Size(FVector2D(1600.0, 800.0)).HorizontalOnly(bHorizontalOnly);
	Root->SetRenderTransformPivot(FVector2D(0.5f, 0.5f));
	Root->SetVisibility(EVisibility::Collapsed);
	F->Widget = Root;

	TWeakPtr<FFloater> Weak = F;
	Canvas->AddSlot()
		.Offset(TAttribute<FMargin>::CreateLambda([Weak]()
		{
			if (TSharedPtr<FFloater> P = Weak.Pin())
			{
				return FMargin(P->Position.X, P->Position.Y, 0.f, 0.f);
			}
			return FMargin(-3000.f, -3000.f, 0.f, 0.f);
		}))
		.Alignment(FVector2D(0.5f, 0.5f))
		.AutoSize(true)
		[
			Root
		];

	Floaters.Add(F);
}

void UDamageFloaterSubsystem::ShowRing(FVector WorldLocation, FLinearColor Color, float LifeSeconds, bool bUpright)
{
	if (!EnsureCanvas())
	{
		return;
	}

	TSharedPtr<FFloater> F = MakeShared<FFloater>();
	F->WorldLocation = WorldLocation;
	F->StartSeconds = FPlatformTime::Seconds();
	F->LifeSeconds = FMath::Max(LifeSeconds, 0.1f);
	F->Rise = 0.f;
	F->PopFrom = 0.2f;   // 작게 시작해서 수명 내내 퍼진다
	F->PopTime = 1.f;
	F->bNoStack = true;

	TSharedRef<SWidget> Root = SNew(SGroundRing).Color(Color).Size(bUpright ? FVector2D(340.0, 340.0) : FVector2D(420.0, 130.0)).InnerRatio(bUpright ? 0.9f : 0.72f);
	Root->SetRenderTransformPivot(FVector2D(0.5f, 0.5f));
	Root->SetVisibility(EVisibility::Collapsed);
	F->Widget = Root;

	TWeakPtr<FFloater> Weak = F;
	Canvas->AddSlot()
		.Offset(TAttribute<FMargin>::CreateLambda([Weak]()
		{
			if (TSharedPtr<FFloater> P = Weak.Pin())
			{
				return FMargin(P->Position.X, P->Position.Y, 0.f, 0.f);
			}
			return FMargin(-3000.f, -3000.f, 0.f, 0.f);
		}))
		.Alignment(FVector2D(0.5f, 0.5f))
		.AutoSize(true)
		[
			Root
		];

	Floaters.Add(F);
}

void UDamageFloaterSubsystem::ShowShield(FVector WorldLocation, FLinearColor Color, float LifeSeconds)
{
	if (!EnsureCanvas())
	{
		return;
	}

	TSharedPtr<FFloater> F = MakeShared<FFloater>();
	F->WorldLocation = WorldLocation;
	F->StartSeconds = FPlatformTime::Seconds();
	F->LifeSeconds = FMath::Max(LifeSeconds, 0.1f);
	F->Rise = 0.f;
	F->PopFrom = 0.7f;   // 살짝 작게 시작해 팽팽하게 펴진다
	F->PopTime = 0.15f;
	F->bNoStack = true;

	TSharedRef<SWidget> Root = SNew(SHexShield).Color(Color);
	Root->SetRenderTransformPivot(FVector2D(0.5f, 0.5f));
	Root->SetVisibility(EVisibility::Collapsed);
	F->Widget = Root;

	TWeakPtr<FFloater> Weak = F;
	Canvas->AddSlot()
		.Offset(TAttribute<FMargin>::CreateLambda([Weak]()
		{
			if (TSharedPtr<FFloater> P = Weak.Pin())
			{
				return FMargin(P->Position.X, P->Position.Y, 0.f, 0.f);
			}
			return FMargin(-3000.f, -3000.f, 0.f, 0.f);
		}))
		.Alignment(FVector2D(0.5f, 0.5f))
		.AutoSize(true)
		[
			Root
		];

	Floaters.Add(F);
}

void UDamageFloaterSubsystem::ShowLightning(FVector WorldLocation, FLinearColor Color, float LifeSeconds)
{
	if (!EnsureCanvas())
	{
		return;
	}

	TSharedPtr<FFloater> F = MakeShared<FFloater>();
	F->WorldLocation = WorldLocation;
	F->StartSeconds = FPlatformTime::Seconds();
	F->LifeSeconds = FMath::Max(LifeSeconds, 0.1f);
	F->Rise = 0.f;
	F->PopFrom = 0.5f;
	F->PopTime = 0.25f;
	F->bNoStack = true;

	TSharedRef<SWidget> Root = SNew(SLightning).Color(Color).Salt(FMath::Rand());
	Root->SetRenderTransformPivot(FVector2D(0.5f, 0.5f));
	Root->SetVisibility(EVisibility::Collapsed);
	F->Widget = Root;

	TWeakPtr<FFloater> Weak = F;
	Canvas->AddSlot()
		.Offset(TAttribute<FMargin>::CreateLambda([Weak]()
		{
			if (TSharedPtr<FFloater> P = Weak.Pin())
			{
				return FMargin(P->Position.X, P->Position.Y, 0.f, 0.f);
			}
			return FMargin(-3000.f, -3000.f, 0.f, 0.f);
		}))
		.Alignment(FVector2D(0.5f, 0.5f))
		.AutoSize(true)
		[
			Root
		];

	Floaters.Add(F);
}

void UDamageFloaterSubsystem::EnsureKeyIcon()
{
	if (KeyIcon.IsValid() || bKeyIconFailed)
	{
		return;
	}
	if (!EnsureCanvas())
	{
		return;
	}
	// 사용자가 그려 준 아이콘 파일을 읽어 온다 (없으면 아이콘 없이 넘어감)
	const FString Path = FPaths::ProjectContentDir() / TEXT("UI/Icons/Key_LeftShift.png");
	KeyTexture = FImageUtils::ImportFileAsTexture2D(Path);
	if (!KeyTexture)
	{
		bKeyIconFailed = true;
		UE_LOG(LogTemp, Warning, TEXT("[극한회피] 키 아이콘을 못 읽음: %s"), *Path);
		return;
	}
	KeyBrush = MakeShared<FSlateBrush>();
	KeyBrush->SetResourceObject(KeyTexture);
	KeyBrush->ImageSize = FVector2f(float(KeyTexture->GetSizeX()), float(KeyTexture->GetSizeY()));
	KeyBrush->DrawAs = ESlateBrushDrawType::Image;

	SAssignNew(KeyIcon, SPerfectDodgeKey).Brush(KeyBrush.Get());
	KeyIcon->SetVisibility(EVisibility::HitTestInvisible);
	// 오른쪽 아래 구석: 위젯의 오른쪽 아래가 화면 구석에서 (60, 60) 떨어진 곳
	Canvas->AddSlot()
		.Anchors(FAnchors(1.f, 1.f))
		.Alignment(FVector2D(1.0, 1.0))
		.Offset(FMargin(-60.f, -60.f, 170.f, 190.f))
		[
			KeyIcon.ToSharedRef()
		];
}

void UDamageFloaterSubsystem::ShowDashPrompt(float LifeSeconds)
{
	EnsureKeyIcon();
	if (KeyIcon.IsValid())
	{
		KeyIcon->ActivateFor(LifeSeconds);
	}
}

void UDamageFloaterSubsystem::ShowShadowSmoke(FVector WorldLocation, float LifeSeconds)
{
	if (!EnsureCanvas())
	{
		return;
	}
	const float Life = FMath::Max(LifeSeconds, 0.3f);

	// 화면 전체를 덮는 검은 연기 (캐릭터 주변이 아니라 화면 가운데에서 가장자리로 번지는 연기 줄기 + 가장자리 연기 덩이)
	{
		TSharedRef<SWidget> W = SNew(SShadowSmoke).LifeSeconds(Life).bScreenEdges(true);
		W->SetVisibility(EVisibility::HitTestInvisible);
		Canvas->AddSlot()
			.Anchors(FAnchors(0.f, 0.f, 1.f, 1.f))
			.Offset(FMargin(0.f))
			[
				W
			];
		FScreenFx Fx;
		Fx.Widget = W;
		Fx.StartSeconds = FPlatformTime::Seconds();
		Fx.LifeSeconds = Life;
		ScreenFxs.Add(Fx);
	}
}

void UDamageFloaterSubsystem::ShowSpeedLines(float LifeSeconds)
{
	if (!EnsureCanvas())
	{
		return;
	}
	TSharedRef<SWidget> W = SNew(SSpeedLines).LifeSeconds(LifeSeconds);
	W->SetVisibility(EVisibility::HitTestInvisible);
	Canvas->AddSlot()
		.Anchors(FAnchors(0.f, 0.f, 1.f, 1.f))
		.Offset(FMargin(0.f))
		[
			W
		];
	FScreenFx Fx;
	Fx.Widget = W;
	Fx.StartSeconds = FPlatformTime::Seconds();
	Fx.LifeSeconds = LifeSeconds;
	ScreenFxs.Add(Fx);
}

void UDamageFloaterSubsystem::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);

	// 화면 전체 효과: 매 프레임 다시 그리게 하고, 수명이 끝나면 뺀다
	if (Canvas.IsValid())
	{
		const double NowFx = FPlatformTime::Seconds();
		for (int32 i = ScreenFxs.Num() - 1; i >= 0; --i)
		{
			FScreenFx& Fx = ScreenFxs[i];
			if (!Fx.Widget.IsValid() || NowFx - Fx.StartSeconds >= Fx.LifeSeconds)
			{
				if (Fx.Widget.IsValid())
				{
					Canvas->RemoveSlot(Fx.Widget.ToSharedRef());
				}
				ScreenFxs.RemoveAt(i);
				continue;
			}
			Fx.Widget->Invalidate(EInvalidateWidgetReason::Paint);
		}
	}

	// 극한 회피 키 아이콘: 항상 떠 있고, 깜빡임을 위해 매 프레임 다시 그리게 한다
	EnsureKeyIcon();
	if (KeyIcon.IsValid())
	{
		KeyIcon->Invalidate(EInvalidateWidgetReason::Paint);
	}

	if (Floaters.Num() == 0 || !Canvas.IsValid())
	{
		return;
	}

	using namespace DamageFloater;
	const double Now = FPlatformTime::Seconds();
	const float RealDelta = static_cast<float>(FApp::GetDeltaTime()); // 히트스톱에 안 느려지는 실제 프레임 시간
	const APlayerController* PC = GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr;

	for (int32 i = Floaters.Num() - 1; i >= 0; --i)
	{
		FFloater& F = *Floaters[i];
		const float T = static_cast<float>((Now - F.StartSeconds) / F.LifeSeconds);
		if (T >= 1.f || !F.Widget.IsValid())
		{
			if (F.Widget.IsValid())
			{
				Canvas->RemoveSlot(F.Widget.ToSharedRef());
			}
			Floaters.RemoveAt(i);
			continue;
		}

		FVector2D Screen;
		const bool bOnScreen = PC && UWidgetLayoutLibrary::ProjectWorldLocationToWidgetPosition(PC, F.WorldLocation, Screen, false);

		// 밀려 올라가는 건 부드럽게 따라간다
		F.StackOffset = FMath::FInterpTo(F.StackOffset, F.StackTarget, RealDelta, 18.f);

		// 처음엔 빠르게, 끝으로 갈수록 느리게 떠오른다
		const float Rise = F.Rise * (1.f - FMath::Square(1.f - T));
		F.Position = Screen + F.Jitter - FVector2D(0.0, Rise + F.StackOffset);

		// 뒤쪽 40%에서 서서히 사라진다
		const float Opacity = T < 0.6f ? 1.f : 1.f - (T - 0.6f) / 0.4f;

		// 처음 순간 크게 튀었다가 제 크기로 (치명타는 더 크게)
		const float Scale = T < F.PopTime ? FMath::Lerp(F.PopFrom, 1.f, T / F.PopTime) : 1.f;

		F.Widget->SetRenderOpacity(Opacity);
		F.Widget->SetRenderTransform(FSlateRenderTransform(Scale));
		F.Widget->SetVisibility(bOnScreen ? EVisibility::HitTestInvisible : EVisibility::Collapsed);
	}
}

void UDamageFloaterSubsystem::Deinitialize()
{
	if (Canvas.IsValid())
	{
		if (UGameViewportClient* Viewport = GetWorld() ? GetWorld()->GetGameViewport() : nullptr)
		{
			Viewport->RemoveViewportWidgetContent(Canvas.ToSharedRef());
		}
	}
	Floaters.Empty();
	ScreenFxs.Empty();
	KeyIcon.Reset();
	KeyBrush.Reset();
	KeyTexture = nullptr;
	Canvas.Reset();
	Super::Deinitialize();
}

#include "DamageFloaterSubsystem.h"

#include "Blueprint/WidgetLayoutLibrary.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "HAL/PlatformTime.h"
#include "Math/RandomStream.h"
#include "Misc/App.h"
#include "Misc/Paths.h"
#include "Rendering/DrawElements.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Layout/SConstraintCanvas.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SLeafWidget.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"

namespace DamageFloater
{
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
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs)
	{
		Color = InArgs._Color;
		Size = InArgs._Size;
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

		FLinearColor Glow = Color;
		Glow.A = 0.55f;
		FLinearColor Core = FMath::Lerp(Color, FLinearColor::White, 0.35f);
		Core.A = 1.f;

		// 가로선은 길게, 세로선은 짧게. 바깥 번짐 + 가운데 밝은 심
		AddLine(FVector2f(1.f, 0.f), Local.X * 0.5f, 14.f, Glow);
		AddLine(FVector2f(1.f, 0.f), Local.X * 0.5f, 2.5f, Core);
		AddLine(FVector2f(0.f, 1.f), Local.Y * 0.5f, 12.f, Glow);
		AddLine(FVector2f(0.f, 1.f), Local.Y * 0.5f, 2.f, Core);
		// 가운데 빛 덩어리
		AddLine(FVector2f(1.f, 0.f), 40.f, 40.f, Glow);

		FSlateDrawElement::MakeCustomVerts(OutDrawElements, LayerId, Handle, Verts, Indexes, nullptr, 0, 0);
		return LayerId;
	}

private:
	FLinearColor Color;
	FVector2D Size;
};

// 바닥에 누운 것처럼 납작한 고리 (T-39 극한 회피). 크기는 떠 있는 동안 커지고(PopFrom), 두께는 바깥이 진하고 안쪽이 투명
class SGroundRing : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SGroundRing) : _Color(FLinearColor::White), _Size(FVector2D(360.0, 120.0)) {}
		SLATE_ARGUMENT(FLinearColor, Color)
		SLATE_ARGUMENT(FVector2D, Size)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs)
	{
		Color = InArgs._Color;
		Size = InArgs._Size;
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
		constexpr float InnerR = 0.72f;  // 안쪽 테두리 (투명)
		constexpr float MidR = 0.93f;    // 가장 진한 곳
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

			FLinearColor CIn(1.f, 1.f, 1.f, 0.f);
			FLinearColor COut(1.f, 1.f, 1.f, L.Alpha * Opacity);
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
	};
	TArray<FLine> Lines;
	double Start = 0.0;
	float Life = 0.5f;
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

void UDamageFloaterSubsystem::ShowLabel(FVector WorldLocation, const FString& Text, FLinearColor Color)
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

	// Roboto에는 한글이 없어서 엔진에 들어 있는 DroidSansFallback을 쓴다
	FSlateFontInfo Font(FPaths::EngineContentDir() / TEXT("Slate/Fonts/DroidSansFallback.ttf"), 40);
	Font.OutlineSettings.OutlineSize = 3;
	Font.OutlineSettings.OutlineColor = FLinearColor(0.f, 0.f, 0.f, 0.9f);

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

void UDamageFloaterSubsystem::ShowCrossFlare(FVector WorldLocation, FLinearColor Color, float LifeSeconds)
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

	TSharedRef<SWidget> Root = SNew(SCrossFlare).Color(Color).Size(FVector2D(1600.0, 800.0));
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

void UDamageFloaterSubsystem::ShowRing(FVector WorldLocation, FLinearColor Color, float LifeSeconds)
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

	TSharedRef<SWidget> Root = SNew(SGroundRing).Color(Color).Size(FVector2D(420.0, 130.0));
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
	Canvas.Reset();
	Super::Deinitialize();
}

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
		if (FVector::DistSquared(Old->WorldLocation, WorldLocation) < FMath::Square(StackRadiusCm))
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

void UDamageFloaterSubsystem::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);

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
		const float Rise = (F.bCritical ? CriticalRise : NormalRise) * (1.f - FMath::Square(1.f - T));
		F.Position = Screen + F.Jitter - FVector2D(0.0, Rise + F.StackOffset);

		// 뒤쪽 40%에서 서서히 사라진다
		const float Opacity = T < 0.6f ? 1.f : 1.f - (T - 0.6f) / 0.4f;

		// 처음 순간 크게 튀었다가 제 크기로 (치명타는 더 크게)
		const float PopTime = F.bCritical ? 0.12f : 0.08f;
		const float PopFrom = F.bCritical ? 2.0f : 1.35f;
		const float Scale = T < PopTime ? FMath::Lerp(PopFrom, 1.f, T / PopTime) : 1.f;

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
	Canvas.Reset();
	Super::Deinitialize();
}

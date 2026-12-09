#include "SnowOverlaySubsystem.h"

#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Rendering/DrawElements.h"
#include "Styling/CoreStyle.h"
#include "Widgets/SLeafWidget.h"

DEFINE_LOG_CATEGORY_STATIC(LogSnow, Log, All);

static TAutoConsoleVariable<int32> CVarRivenSnow(
	TEXT("riven.Snow"), 1,
	TEXT("눈 내리기: 0 = 끔, 1 = 유적 맵(이름에 Ruins)만, 2 = 모든 맵"),
	ECVF_Default);

namespace
{
	// 눈송이 N개를 화면 위에 그린다. 위치는 시간과 눈송이 번호만으로 계산하므로 상태가 없다
	class SSnowField : public SLeafWidget
	{
	public:
		SLATE_BEGIN_ARGS(SSnowField) : _Count(280), _Wind(40.f) {}
			SLATE_ARGUMENT(int32, Count)
			SLATE_ARGUMENT(float, Wind)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs)
		{
			Count = InArgs._Count;
			Wind = InArgs._Wind;
			Start = FPlatformTime::Seconds();
		}

		virtual FVector2D ComputeDesiredSize(float) const override
		{
			return FVector2D(1.0, 1.0);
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
			const FVector2f Size = FVector2f(AllottedGeometry.GetLocalSize());
			const float W = Size.X;
			const float H = Size.Y;
			const double T = FPlatformTime::Seconds() - Start;

			TArray<FSlateVertex> Verts;
			TArray<SlateIndex> Indexes;
			Verts.Reserve(Count * 4);
			Indexes.Reserve(Count * 6);

			for (int32 i = 0; i < Count; ++i)
			{
				const float R1 = FMath::Frac(FMath::Sin(i * 12.9898f) * 43758.5453f);
				const float R2 = FMath::Frac(FMath::Sin(i * 78.233f + 1.7f) * 24634.6345f);
				const float R3 = FMath::Frac(FMath::Sin(i * 39.346f + 4.1f) * 31415.9265f);
				const float D = R3 * R3; // 0(먼 것)~1(가까운 것), 먼 것이 더 많다

				const float Half = 0.8f + 2.6f * D;
				const float Speed = 35.f + 150.f * D;
				const float Alpha = 0.18f + 0.7f * D;

				float Y = FMath::Fmod(static_cast<float>(R2 * H + T * Speed), H + 20.f) - 10.f;
				float X = FMath::Fmod(static_cast<float>(R1 * W + T * Wind * (0.4f + D) + FMath::Sin(T * 0.7 + i) * 14.f * D), W + 40.f);
				if (X < 0.f)
				{
					X += W + 40.f;
				}
				X -= 20.f;

				const FColor Col = (FLinearColor(0.92f, 0.95f, 1.f, Alpha) * InWidgetStyle.GetColorAndOpacityTint()).ToFColor(true);
				const SlateIndex Base = static_cast<SlateIndex>(Verts.Num());
				Verts.Add(FSlateVertex::Make(Xf, FVector2f(X - Half, Y - Half), UV, UV, Col));
				Verts.Add(FSlateVertex::Make(Xf, FVector2f(X + Half, Y - Half), UV, UV, Col));
				Verts.Add(FSlateVertex::Make(Xf, FVector2f(X + Half, Y + Half), UV, UV, Col));
				Verts.Add(FSlateVertex::Make(Xf, FVector2f(X - Half, Y + Half), UV, UV, Col));
				Indexes.Append({ Base, static_cast<SlateIndex>(Base + 1), static_cast<SlateIndex>(Base + 2),
					Base, static_cast<SlateIndex>(Base + 2), static_cast<SlateIndex>(Base + 3) });
			}
			FSlateDrawElement::MakeCustomVerts(OutDrawElements, LayerId, Handle, Verts, Indexes, nullptr, 0, 0);
			return LayerId;
		}

	private:
		int32 Count = 280;
		float Wind = 40.f;
		double Start = 0.0;
	};
}

bool USnowOverlaySubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	const UWorld* World = Cast<UWorld>(Outer);
	return World && World->IsGameWorld();
}

void USnowOverlaySubsystem::OnWorldBeginPlay(UWorld& InWorld)
{
	Super::OnWorldBeginPlay(InWorld);

	const int32 Mode = CVarRivenSnow.GetValueOnGameThread();
	if (Mode <= 0)
	{
		return;
	}
	if (Mode == 1 && !InWorld.GetMapName().Contains(TEXT("Ruins")))
	{
		return;
	}
	UGameViewportClient* Viewport = InWorld.GetGameViewport();
	if (!Viewport)
	{
		return;
	}

	TSharedRef<SSnowField> Field = SNew(SSnowField).Count(280).Wind(40.f);
	Field->SetVisibility(EVisibility::HitTestInvisible);
	Overlay = Field;
	Viewport->AddViewportWidgetContent(Field, 5); // 번개와 글자(20)보다 아래, 게임 화면 위
	UE_LOG(LogSnow, Log, TEXT("눈 켜짐 (%s)"), *InWorld.GetMapName());
}

void USnowOverlaySubsystem::Deinitialize()
{
	if (Overlay.IsValid())
	{
		if (UWorld* World = GetWorld())
		{
			if (UGameViewportClient* Viewport = World->GetGameViewport())
			{
				Viewport->RemoveViewportWidgetContent(Overlay.ToSharedRef());
			}
		}
		Overlay.Reset();
	}
	Super::Deinitialize();
}

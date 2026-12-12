#include "BTTask_TalisUltBlackout.h"

#include "AIController.h"
#include "BehaviorTree/BehaviorTreeComponent.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/LightComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/SkyLightComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Pawn.h"
#include "Kismet/GameplayStatics.h"
#include "NiagaraComponent.h"
#include "NiagaraFunctionLibrary.h"
#include "NiagaraSystem.h"
#include "Particles/ParticleSystem.h"
#include "Particles/ParticleSystemComponent.h"

DEFINE_LOG_CATEGORY_STATIC(LogUltBlackout, Log, All);

namespace
{
	struct FUltBlackoutMemory
	{
		float Elapsed = 0.f;
		double StartTime = 0.0;
		float NextFlicker = 0.f;
		float FlickerRemain = 0.f;
		bool bApplied = false;
		bool bRevealStarted = false;
		TWeakObjectPtr<UNiagaraComponent> StreakComp;
		TWeakObjectPtr<UPointLightComponent> BossLight;
		TWeakObjectPtr<UParticleSystemComponent> HideCloud;
	};

	constexpr float FlickerDuration = 0.2f;

	// 암막 동안 밝기를 낮춘 맵 조명과 그 원래 밝기. 복원할 때 이 값으로 정확히 되돌린다
	struct FSavedLight
	{
		TWeakObjectPtr<ULightComponent> Light;
		TWeakObjectPtr<USkyLightComponent> Sky;
		float Original = 0.f;
	};
	TArray<FSavedLight> GSavedLights;

	void SaveWorldLights(UWorld* World)
	{
		GSavedLights.Reset();
		for (TActorIterator<AActor> It(World); It; ++It)
		{
			TArray<ULightComponent*> Lights;
			It->GetComponents<ULightComponent>(Lights);
			for (ULightComponent* L : Lights)
			{
				FSavedLight S;
				S.Light = L;
				S.Original = L->Intensity;
				GSavedLights.Add(S);
			}
			TArray<USkyLightComponent*> Skies;
			It->GetComponents<USkyLightComponent>(Skies);
			for (USkyLightComponent* K : Skies)
			{
				FSavedLight S;
				S.Sky = K;
				S.Original = K->Intensity;
				GSavedLights.Add(S);
			}
		}
	}

	void ApplyWorldLightScale(float Scale)
	{
		for (const FSavedLight& S : GSavedLights)
		{
			if (ULightComponent* L = S.Light.Get())
			{
				L->SetIntensity(S.Original * Scale);
			}
			else if (USkyLightComponent* K = S.Sky.Get())
			{
				K->SetIntensity(S.Original * Scale);
			}
		}
	}
}

UBTTask_TalisUltBlackout::UBTTask_TalisUltBlackout()
{
	NodeName = TEXT("Talis Ult Blackout");
	bNotifyTick = true;
	bNotifyTaskFinished = true;

	// 코드로 그린 번개/섬광/고리는 쓰지 않는다 (사용자가 별로라고 함).
	// 연기 FX는 사용자가 원하지 않아서 기본값은 전부 비어 있다 (HideCloudFx / FlickerBurstFx / RevealBurstFx).
	// 휙 나타날 때는 연기가 아니라 화면이 빛으로 하얗게 쏟아지는 연출 (카잔 레퍼런스)
}

uint16 UBTTask_TalisUltBlackout::GetInstanceMemorySize() const
{
	return sizeof(FUltBlackoutMemory);
}

FString UBTTask_TalisUltBlackout::GetStaticDescription() const
{
	return FString::Printf(TEXT("맵 조명 %.0f%%로 %.1f초 + 보스에 점조명·빛줄기, 빛 깜빡임·번개, 끝에 번쩍이며 복원"), WorldLightScale * 100.f, HideSeconds);
}

EBTNodeResult::Type UBTTask_TalisUltBlackout::ExecuteTask(UBehaviorTreeComponent& OwnerComp, uint8* NodeMemory)
{
	FUltBlackoutMemory* Mem = new (NodeMemory) FUltBlackoutMemory();

	const AAIController* AI = OwnerComp.GetAIOwner();
	APawn* Pawn = AI ? AI->GetPawn() : nullptr;
	UWorld* World = Pawn ? Pawn->GetWorld() : nullptr;
	if (!World)
	{
		return EBTNodeResult::Failed;
	}

	Mem->StartTime = World->GetTimeSeconds();
	Mem->NextFlicker = FMath::FRandRange(FlickerInterval.X, FlickerInterval.Y);
	Mem->bApplied = true;

	// 맵 조명을 먼저 저장해 두고 (보스 점조명은 그 뒤에 붙인다), 이후 틱에서 서서히 낮춘다
	SaveWorldLights(World);

	if (bHideBoss)
	{
		Pawn->SetActorHiddenInGame(true);
	}
	if (DarkAlpha > 0.f)
	{
		if (APlayerCameraManager* PCM = UGameplayStatics::GetPlayerCameraManager(World, 0))
		{
			PCM->StartCameraFade(0.f, DarkAlpha, FadeInSeconds, FLinearColor::Black, false, true);
		}
	}

	// 보스에게 차가운 점조명을 붙인다: 어둠 속에서 보스만 빛을 받는다
	if (BossLightIntensity > 0.f)
	{
		UPointLightComponent* PL = NewObject<UPointLightComponent>(Pawn, NAME_None, RF_Transient);
		PL->SetMobility(EComponentMobility::Movable);
		PL->SetIntensity(BossLightIntensity);
		PL->SetAttenuationRadius(BossLightRadius);
		PL->SetLightColor(BossLightColor);
		PL->SetCastShadows(false);
		PL->SetupAttachment(Pawn->GetRootComponent());
		PL->SetRelativeLocation(FVector(0.f, 0.f, 120.f));
		PL->RegisterComponent();
		Mem->BossLight = PL;
	}

	// 보스 몸에 빛줄기를 붙인다
	if (!StreakFx.IsNull())
	{
		if (UNiagaraSystem* Sys = StreakFx.LoadSynchronous())
		{
			Mem->StreakComp = UNiagaraFunctionLibrary::SpawnSystemAttached(
				Sys, Pawn->GetRootComponent(), NAME_None, FVector(0.f, 0.f, 20.f), FRotator::ZeroRotator,
				EAttachLocation::KeepRelativeOffset, true);
		}
		else
		{
			UE_LOG(LogUltBlackout, Warning, TEXT("StreakFx를 불러오지 못함: %s"), *StreakFx.ToString());
		}
	}

	// 숨어 있는 동안 보스 위치에 붙어 있는 연기 (지정했을 때만)
	if (!HideCloudFx.IsNull())
	{
		if (UParticleSystem* Cloud = HideCloudFx.LoadSynchronous())
		{
			Mem->HideCloud = UGameplayStatics::SpawnEmitterAttached(
				Cloud, Pawn->GetRootComponent(), NAME_None, FVector(0.f, 0.f, FxHeightCm), FRotator::ZeroRotator,
				EAttachLocation::KeepRelativeOffset, true);
		}
		else
		{
			UE_LOG(LogUltBlackout, Warning, TEXT("HideCloudFx를 불러오지 못함: %s"), *HideCloudFx.ToString());
		}
	}

	const FString Msg = FString::Printf(TEXT("[UltBlackout] 암막 시작 (%.1f초 예정, 조명 %d개)"), HideSeconds, GSavedLights.Num());
	UE_LOG(LogUltBlackout, Log, TEXT("%s t=%.2f"), *Msg, Mem->StartTime);
	if (bShowDebugMessage && GEngine)
	{
		GEngine->AddOnScreenDebugMessage(-1, 5.f, FColor::Orange, Msg);
	}
	return EBTNodeResult::InProgress;
}

void UBTTask_TalisUltBlackout::TickTask(UBehaviorTreeComponent& OwnerComp, uint8* NodeMemory, float DeltaSeconds)
{
	FUltBlackoutMemory* Mem = reinterpret_cast<FUltBlackoutMemory*>(NodeMemory);
	Mem->Elapsed += DeltaSeconds;

	const AAIController* AI = OwnerComp.GetAIOwner();
	APawn* Pawn = AI ? AI->GetPawn() : nullptr;
	UWorld* World = Pawn ? Pawn->GetWorld() : nullptr;

	// 빛 깜빡임: 일정 간격으로 맵 조명이 순간 되살아났다 다시 어두워지고, 보스 근처에 번개가 떨어진다.
	// 끝나기 0.5초 전부터는 깜빡이지 않는다 (마지막 번쩍임을 살리기 위해)
	if (Mem->Elapsed >= HideSeconds)
	{
		// ---- 나타남: 보스가 나타나고 맵 조명이 치솟았다가 서서히 원래대로 풀린다 ----
		const float U = Mem->Elapsed - HideSeconds;
		if (!Mem->bRevealStarted)
		{
			Mem->bRevealStarted = true;
			if (Pawn)
			{
				Pawn->SetActorHiddenInGame(false);
			}
			if (UPointLightComponent* PL = Mem->BossLight.Get())
			{
				PL->DestroyComponent();
			}
			if (UNiagaraComponent* Streak = Mem->StreakComp.Get())
			{
				Streak->DestroyComponent();
			}
			if (UParticleSystemComponent* Cloud = Mem->HideCloud.Get())
			{
				Cloud->DestroyComponent();
			}
			// 휙 나타나는 순간 한 번 터지는 FX
			if (World && Pawn && !RevealBurstFx.IsNull())
			{
				if (UParticleSystem* Burst = RevealBurstFx.LoadSynchronous())
				{
					UGameplayStatics::SpawnEmitterAtLocation(World, Burst, Pawn->GetActorLocation() + FVector(0.f, 0.f, FxHeightCm),
						FRotator::ZeroRotator, FVector(RevealBurstScale), true);
				}
			}
			if (World && RevealFlashAlpha > 0.f)
			{
				if (APlayerCameraManager* PCM = UGameplayStatics::GetPlayerCameraManager(World, 0))
				{
					PCM->StartCameraFade(RevealFlashAlpha, 0.f, RevealSeconds, RevealFlashColor, false, false);
				}
			}
		}
		const float Rise = FMath::Min(FloodRiseSeconds, RevealSeconds * 0.8f);
		float Scale;
		if (U < Rise)
		{
			Scale = FMath::Lerp(WorldLightScale, FloodPeak, FMath::Clamp(U / Rise, 0.f, 1.f));
		}
		else
		{
			const float A = FMath::Clamp((U - Rise) / FMath::Max(RevealSeconds - Rise, KINDA_SMALL_NUMBER), 0.f, 1.f);
			Scale = FMath::Lerp(FloodPeak, 1.f, FMath::Square(A)); // 하얗게 오래 남았다가 끝에서 풀림
		}
		ApplyWorldLightScale(Scale);

		if (U >= RevealSeconds)
		{
			FinishLatentTask(OwnerComp, EBTNodeResult::Succeeded);
		}
		return;
	}

	if (World && Mem->Elapsed >= Mem->NextFlicker && Mem->Elapsed < HideSeconds - 0.5f)
	{
		Mem->NextFlicker = Mem->Elapsed + FMath::FRandRange(FlickerInterval.X, FlickerInterval.Y);
		Mem->FlickerRemain = FlickerDuration;

		// 껌뻑일 때마다 보스 위치에서 한 번 터지는 FX
		if (!FlickerBurstFx.IsNull())
		{
			if (UParticleSystem* Burst = FlickerBurstFx.LoadSynchronous())
			{
				UGameplayStatics::SpawnEmitterAtLocation(World, Burst, Pawn->GetActorLocation() + FVector(0.f, 0.f, FxHeightCm),
					FRotator::ZeroRotator, FVector(FlickerBurstScale), true);
			}
			else
			{
				UE_LOG(LogUltBlackout, Warning, TEXT("FlickerBurstFx를 불러오지 못함: %s"), *FlickerBurstFx.ToString());
			}
		}

		// 번개 FX는 에셋(BoltFx)을 지정했을 때만 소환한다. 지정이 없으면 조명 깜빡임만 일어난다
		if (!BoltFx.IsNull())
		{
			if (UNiagaraSystem* Sys = BoltFx.LoadSynchronous())
			{
				const FVector2D Off = FMath::RandPointInCircle(BoltRadius);
				const FVector Loc = Pawn->GetActorLocation() + FVector(Off.X, Off.Y, -80.f);
				UNiagaraFunctionLibrary::SpawnSystemAtLocation(World, Sys, Loc, FRotator::ZeroRotator);
			}
		}
	}

	// 맵 조명 밝기: 서서히 낮추고, 깜빡이는 순간에는 FlickerStrength만큼 되살린다
	const float FadeIn = FadeInSeconds > KINDA_SMALL_NUMBER ? FMath::Clamp(Mem->Elapsed / FadeInSeconds, 0.f, 1.f) : 1.f;
	float Scale = FMath::Lerp(1.f, WorldLightScale, FadeIn);
	if (Mem->FlickerRemain > 0.f)
	{
		Mem->FlickerRemain = FMath::Max(0.f, Mem->FlickerRemain - DeltaSeconds);
		Scale = FMath::Lerp(Scale, 1.f, FlickerStrength * (Mem->FlickerRemain / FlickerDuration));
	}
	ApplyWorldLightScale(Scale);
}

EBTNodeResult::Type UBTTask_TalisUltBlackout::AbortTask(UBehaviorTreeComponent& OwnerComp, uint8* NodeMemory)
{
	return EBTNodeResult::Aborted;
}

void UBTTask_TalisUltBlackout::OnTaskFinished(UBehaviorTreeComponent& OwnerComp, uint8* NodeMemory, EBTNodeResult::Type TaskResult)
{
	Restore(OwnerComp, NodeMemory, TaskResult == EBTNodeResult::Succeeded ? TEXT("정상 종료") : TEXT("중단"));
	Super::OnTaskFinished(OwnerComp, NodeMemory, TaskResult);
}

// 조명, 숨김, FX를 원래대로 돌린다. 정상 종료와 중단 모두 여기를 지난다
void UBTTask_TalisUltBlackout::Restore(UBehaviorTreeComponent& OwnerComp, uint8* NodeMemory, const TCHAR* Why)
{
	FUltBlackoutMemory* Mem = reinterpret_cast<FUltBlackoutMemory*>(NodeMemory);
	if (!Mem->bApplied)
	{
		return;
	}
	Mem->bApplied = false;

	// 맵 조명을 원래 밝기로 (한 번에 되돌아오므로 정상 종료에서는 "빛이 쏟아지는" 번쩍임이 된다)
	ApplyWorldLightScale(1.f);
	GSavedLights.Reset();

	if (UNiagaraComponent* Streak = Mem->StreakComp.Get())
	{
		Streak->DestroyComponent();
	}
	if (UPointLightComponent* PL = Mem->BossLight.Get())
	{
		PL->DestroyComponent();
	}
	if (UParticleSystemComponent* Cloud = Mem->HideCloud.Get())
	{
		Cloud->DestroyComponent();
	}

	const AAIController* AI = OwnerComp.GetAIOwner();
	APawn* Pawn = AI ? AI->GetPawn() : nullptr;
	UWorld* World = Pawn ? Pawn->GetWorld() : OwnerComp.GetWorld();

	if (Pawn)
	{
		Pawn->SetActorHiddenInGame(false);
	}
	if (World)
	{
		if (APlayerCameraManager* PCM = UGameplayStatics::GetPlayerCameraManager(World, 0))
		{
			const bool bNormal = (FCString::Strcmp(Why, TEXT("정상 종료")) == 0);
			if (bNormal)
			{
				// 정상 종료: 나타남 구간에서 이미 흰 빛이 풀렸으므로 여기서 다시 번쩍이지 않는다
			}
			else if (DarkAlpha > 0.f)
			{
				PCM->StartCameraFade(DarkAlpha, 0.f, FadeOutSeconds, FLinearColor::Black, false, false);
			}
			else
			{
				PCM->StopCameraFade();
			}
		}
		const double Real = World->GetTimeSeconds() - Mem->StartTime;
		const FString Msg = FString::Printf(TEXT("[UltBlackout] 암막 끝 (%s) 실제 %.2f초 / 예정 %.1f초"), Why, Real, HideSeconds);
		UE_LOG(LogUltBlackout, Log, TEXT("%s"), *Msg);
		if (bShowDebugMessage && GEngine)
		{
			GEngine->AddOnScreenDebugMessage(-1, 6.f, FColor::Orange, Msg);
		}
	}
}

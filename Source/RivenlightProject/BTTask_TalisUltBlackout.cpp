#include "BTTask_TalisUltBlackout.h"

#include "AIController.h"
#include "BehaviorTree/BehaviorTreeComponent.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/LightComponent.h"
#include "DashAfterimageComponent.h"
#include "TableValueLibrary.h"
#include "Components/PointLightComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Components/SkyLightComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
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
		TWeakObjectPtr<AActor> EyeActor;
		TWeakObjectPtr<UStaticMeshComponent> Eyes[2];
		TWeakObjectPtr<UDashAfterimageComponent> Afterimage; // 암막 동안 꺼 두는 잔상/연기 부품
		TArray<TWeakObjectPtr<UPrimitiveComponent>> NoOverlap; // 숨은 동안 겹침 판정을 꺼 둔 보스 부품
	};

	// 보스 BP에 같은 이름의 커스텀 이벤트(입력 없음)가 있으면 부른다. 숨어 있는 동안의 걷기는 BP에서 만든다
	void CallBossEvent(APawn* Pawn, const TCHAR* Name)
	{
		UFunction* Fn = Pawn ? Pawn->FindFunction(FName(Name)) : nullptr;
		if (Fn && Fn->NumParms == 0)
		{
			Pawn->ProcessEvent(Fn, nullptr);
		}
		else
		{
			UE_LOG(LogUltBlackout, Log, TEXT("[UltBlackout] 보스 BP에 %s 이벤트가 없음"), Name);
		}
	}

	// 플레이어 공격은 겹침(Overlap) 판정이라, 숨어 있는 동안에는 보스 부품의 겹침을 꺼서 맞지 않게 한다
	void SetBossHittable(FUltBlackoutMemory& Mem, APawn* Pawn, bool bHittable)
	{
		if (bHittable)
		{
			for (const TWeakObjectPtr<UPrimitiveComponent>& C : Mem.NoOverlap)
			{
				if (C.IsValid())
				{
					C->SetGenerateOverlapEvents(true);
				}
			}
			Mem.NoOverlap.Empty();
			return;
		}
		if (!Pawn)
		{
			return;
		}
		TArray<UPrimitiveComponent*> Comps;
		Pawn->GetComponents<UPrimitiveComponent>(Comps);
		for (UPrimitiveComponent* C : Comps)
		{
			if (C && C->GetGenerateOverlapEvents())
			{
				C->SetGenerateOverlapEvents(false);
				Mem.NoOverlap.Add(C);
			}
		}
		UE_LOG(LogUltBlackout, Log, TEXT("[UltBlackout] 숨은 동안 피격 판정 끔: 부품 %d개"), Mem.NoOverlap.Num());
	}

	// 눈 두 개를 head 뼈 앞쪽에 놓는다. 뼈의 축 방향에 기대지 않도록 방향은 보스 몸 기준을 쓴다
	void PlaceEyes(const FUltBlackoutMemory& Mem, APawn* Pawn, const FVector& Offset)
	{
		FVector Head = Pawn->GetActorLocation() + FVector(0.f, 0.f, 150.f);
		if (const USkeletalMeshComponent* Mesh = Pawn->FindComponentByClass<USkeletalMeshComponent>())
		{
			if (Mesh->DoesSocketExist(TEXT("head")))
			{
				Head = Mesh->GetSocketLocation(TEXT("head"));
			}
		}
		const FVector Fwd = Pawn->GetActorForwardVector();
		const FVector Right = Pawn->GetActorRightVector();
		for (int32 i = 0; i < 2; ++i)
		{
			if (UStaticMeshComponent* Eye = Mem.Eyes[i].Get())
			{
				const float Side = i == 0 ? -Offset.Y : Offset.Y;
				Eye->SetWorldLocationAndRotation(Head + Fwd * Offset.X + Right * Side + FVector(0.f, 0.f, Offset.Z),
					FRotator(0.f, Pawn->GetActorRotation().Yaw, 0.f));
			}
		}
	}

	// 보스에서 플레이어 쪽으로 조금 나온 위치에 흰 빛을 둔다 (몸 안쪽에 두면 앞면이 안 밝아진다)
	void PlaceFlashLight(UPointLightComponent* PL, APawn* Pawn, float ForwardCm, float HeightCm)
	{
		FVector Dir = FVector::ForwardVector;
		if (const APawn* Player = UGameplayStatics::GetPlayerPawn(Pawn, 0))
		{
			Dir = (Player->GetActorLocation() - Pawn->GetActorLocation()).GetSafeNormal2D();
		}
		PL->SetWorldLocation(Pawn->GetActorLocation() + Dir * ForwardCm + FVector(0.f, 0.f, HeightCm));
	}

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
	return FString::Printf(TEXT("맵 조명 %.0f%%로 %.1f초, 껌뻑일 때 보스 몸 하얗게 번쩍, 끝에 몸이 하얗게 빛나며 달려듦"), WorldLightScale * 100.f, HideSeconds);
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

	// 조절용 수치는 DT_System의 ULT_ 줄에서 읽는다 (암막이 시작될 때마다 다시 읽음). 줄이 없으면 노드의 값을 쓴다
	auto Table = [](const TCHAR* Row, float Current) { return UTableValueLibrary::GetTuning(FName(Row), Current); };
	HideSeconds = Table(TEXT("ULT_HIDE_SECONDS"), HideSeconds);
	FlickerInterval.X = Table(TEXT("ULT_FLICKER_MIN"), FlickerInterval.X);
	FlickerInterval.Y = Table(TEXT("ULT_FLICKER_MAX"), FlickerInterval.Y);
	FlashSeconds = FMath::Max(Table(TEXT("ULT_FLASH_SECONDS"), FlashSeconds), 0.05f);
	FlashLightIntensity = Table(TEXT("ULT_FLASH_INTENSITY"), FlashLightIntensity);
	RevealLightIntensity = Table(TEXT("ULT_REVEAL_INTENSITY"), RevealLightIntensity);
	RevealSeconds = FMath::Max(Table(TEXT("ULT_REVEAL_SECONDS"), RevealSeconds), 0.2f);
	EyeOffsetCm.X = Table(TEXT("ULT_EYE_FORWARD"), EyeOffsetCm.X);
	EyeOffsetCm.Y = Table(TEXT("ULT_EYE_HALF_GAP"), EyeOffsetCm.Y);
	EyeOffsetCm.Z = Table(TEXT("ULT_EYE_UP"), EyeOffsetCm.Z);
	EyeGlowStrength = Table(TEXT("ULT_EYE_GLOW"), EyeGlowStrength);
	WorldLightScale = FMath::Clamp(Table(TEXT("ULT_WORLD_LIGHT"), WorldLightScale), 0.f, 1.f);
	DarkAlpha = FMath::Clamp(Table(TEXT("ULT_SCREEN_DARK"), DarkAlpha), 0.f, 1.f);
	FlashLightRadius = Table(TEXT("ULT_FLASH_RADIUS"), FlashLightRadius);
	FlashLightForwardCm = Table(TEXT("ULT_FLASH_FORWARD"), FlashLightForwardCm);
	FlashLightHeightCm = Table(TEXT("ULT_FLASH_HEIGHT"), FlashLightHeightCm);
	RevealLightHoldSeconds = Table(TEXT("ULT_REVEAL_HOLD"), RevealLightHoldSeconds);

	Mem->StartTime = World->GetTimeSeconds();
	Mem->NextFlicker = Table(TEXT("ULT_FIRST_FLASH"), FMath::FRandRange(FlickerInterval.X, FlickerInterval.Y)); // 첫 번쩍임은 따로 정한다
	Mem->bApplied = true;

	// 좌우 이동의 기준을 잡고, 시작하자마자 한쪽으로 빠진다
	if (ACharacter* Char = Cast<ACharacter>(Pawn))
	{
		Char->GetCharacterMovement()->StopMovementImmediately();
	}
	// 암막 동안에는 빨간 잔상과 연기를 내지 않는다 (어둠 속에는 눈만 보여야 한다). Restore에서 다시 켠다
	if (UDashAfterimageComponent* Ghost = Pawn->FindComponentByClass<UDashAfterimageComponent>())
	{
		Ghost->SetComponentTickEnabled(false);
		Mem->Afterimage = Ghost;
	}
	// 맵 조명을 먼저 저장해 두고 (보스 점조명은 그 뒤에 붙인다), 이후 틱에서 서서히 낮춘다
	SaveWorldLights(World);

	if (bHideBoss)
	{
		Pawn->SetActorHiddenInGame(true);
	}
	SetBossHittable(*Mem, Pawn, false); // 나타나는 순간(또는 중단)에 다시 켠다
	if (DarkAlpha > 0.f)
	{
		if (APlayerCameraManager* PCM = UGameplayStatics::GetPlayerCameraManager(World, 0))
		{
			PCM->StartCameraFade(0.f, DarkAlpha, FadeInSeconds, FLinearColor::Black, false, true);
		}
	}

	// 보스 몸체를 하얗게 밝힐 흰 점조명. 평소에는 꺼 두고(밝기 0), 껌뻑일 때와 달려들 때만 켠다
	if (FlashLightIntensity > 0.f || RevealLightIntensity > 0.f)
	{
		UPointLightComponent* PL = NewObject<UPointLightComponent>(Pawn, NAME_None, RF_Transient);
		PL->SetMobility(EComponentMobility::Movable);
		PL->SetIntensity(0.f);
		PL->SetAttenuationRadius(FlashLightRadius);
		PL->SetLightColor(FlashLightColor);
		PL->SetCastShadows(false);
		PL->SetupAttachment(Pawn->GetRootComponent());
		PL->RegisterComponent();
		PlaceFlashLight(PL, Pawn, FlashLightForwardCm, FlashLightHeightCm);
		Mem->BossLight = PL;
	}

	// 안광: 엔진의 발광 재질을 입힌 작은 구 두 개. 보스를 숨겨도 보이게 별도 액터에 둔다
	if (bEyeGlow)
	{
		UStaticMesh* Sphere = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Sphere.Sphere"));
		// 갑옷 발광에 쓰고 있어 화면에 나오는 것이 확인된 재질을 쓴다 (엔진 EmissiveMeshMaterial은 화면에 안 나왔음)
		UMaterialInterface* Base = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Characters/Enemies/TalisRibbon/FX/M_ArmorGlow.M_ArmorGlow"));
		AActor* Holder = (Sphere && Base) ? World->SpawnActor<AActor>() : nullptr;
		if (Holder)
		{
			UMaterialInstanceDynamic* Mat = UMaterialInstanceDynamic::Create(Base, Holder);
			Mat->SetVectorParameterValue(TEXT("GlowColor"), FLinearColor(1.f, 0.8f, 0.6f)); // 띠(NS_EyeTrail)와 같은 따뜻한 흰색
			Mat->SetScalarParameterValue(TEXT("Intensity"), EyeGlowStrength);
			for (int32 i = 0; i < 2; ++i)
			{
				UStaticMeshComponent* Eye = NewObject<UStaticMeshComponent>(Holder, NAME_None, RF_Transient);
				Eye->SetMobility(EComponentMobility::Movable);
				Eye->SetStaticMesh(Sphere);
				Eye->SetMaterial(0, Mat);
				Eye->SetCollisionEnabled(ECollisionEnabled::NoCollision);
				Eye->SetCastShadow(false);
				// 네모난 점으로 보이지 않게 가로로 길고 납작한 눈 (앞뒤 6, 가로 7, 세로 3cm)
				Eye->SetWorldScale3D(FVector(0.06f, 0.07f, 0.03f));
				Eye->RegisterComponent();
				Mem->Eyes[i] = Eye;
			}
			Mem->EyeActor = Holder;
			PlaceEyes(*Mem, Pawn, EyeOffsetCm);
			// 눈마다 빛 띠를 붙인다. 눈을 제자리에 놓은 뒤에 붙여야 원점에서부터 선이 그어지지 않는다
			if (UNiagaraSystem* Trail = LoadObject<UNiagaraSystem>(nullptr, TEXT("/Game/Characters/Enemies/TalisRibbon/FX/NS_EyeTrail.NS_EyeTrail")))
			{
				for (int32 i = 0; i < 2; ++i)
				{
					if (UNiagaraComponent* Comp = UNiagaraFunctionLibrary::SpawnSystemAttached(Trail, Mem->Eyes[i].Get(), NAME_None,
						FVector::ZeroVector, FRotator::ZeroRotator, EAttachLocation::KeepRelativeOffset, true))
					{
						Comp->SetUsingAbsoluteScale(true); // 눈을 납작하게 줄인 비율이 띠에 옮겨 가지 않게
						Comp->SetWorldScale3D(FVector::OneVector);
					}
				}
			}
			else
			{
				UE_LOG(LogUltBlackout, Warning, TEXT("NS_EyeTrail을 불러오지 못함"));
			}
			if (const UStaticMeshComponent* Eye = Mem->Eyes[0].Get())
			{
				UE_LOG(LogUltBlackout, Log, TEXT("[UltBlackout] 안광 위치: 눈 %s / 보스 %s"),
					*Eye->GetComponentLocation().ToCompactString(), *Pawn->GetActorLocation().ToCompactString());
			}
		}
		else
		{
			UE_LOG(LogUltBlackout, Warning, TEXT("안광을 만들지 못함 (구 메시 또는 발광 재질 로드 실패)"));
		}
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

	CallBossEvent(Pawn, TEXT("UltHideStart"));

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
	if (Pawn)
	{
		// 숨어 있는 동안에는 플레이어를 바라보게 해서 눈이 보이게 한다 (달려들 방향이기도 하다)
		if (Mem->Elapsed < HideSeconds)
		{
			if (const APawn* Player = UGameplayStatics::GetPlayerPawn(Pawn, 0))
			{
				const FVector To = Player->GetActorLocation() - Pawn->GetActorLocation();
				Pawn->SetActorRotation(FRotator(0.f, To.Rotation().Yaw, 0.f));
			}
		}
		PlaceEyes(*Mem, Pawn, EyeOffsetCm);
	}

	if (Mem->Elapsed >= HideSeconds)
	{
		// ---- 나타남: 보스가 나타나고 맵 조명이 치솟았다가 서서히 원래대로 풀린다 ----
		const float U = Mem->Elapsed - HideSeconds;
		if (!Mem->bRevealStarted)
		{
			Mem->bRevealStarted = true;
			CallBossEvent(Pawn, TEXT("UltHideEnd"));
			SetBossHittable(*Mem, Pawn, true);
			if (Pawn)
			{
				Pawn->SetActorHiddenInGame(false);
			}
			// 보스 빛은 여기서 지우지 않는다: 아래에서 달려드는 동안 몸을 하얗게 밝히고, Restore에서 지운다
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

		// 달려드는 몸체: 최대 밝기를 잠깐 유지하다가 남은 시간 동안 풀린다
		if (UPointLightComponent* PL = Mem->BossLight.Get())
		{
			if (Pawn)
			{
				PlaceFlashLight(PL, Pawn, FlashLightForwardCm, FlashLightHeightCm);
			}
			const float Hold = FMath::Min(RevealLightHoldSeconds, RevealSeconds * 0.9f);
			const float Fall = FMath::Clamp((U - Hold) / FMath::Max(RevealSeconds - Hold, KINDA_SMALL_NUMBER), 0.f, 1.f);
			PL->SetIntensity(RevealLightIntensity * (1.f - FMath::Square(Fall)));
		}

		if (U >= RevealSeconds)
		{
			FinishLatentTask(OwnerComp, EBTNodeResult::Succeeded);
		}
		return;
	}

	if (World && Mem->Elapsed >= Mem->NextFlicker && Mem->Elapsed < HideSeconds - 0.5f)
	{
		Mem->NextFlicker = Mem->Elapsed + FMath::FRandRange(FlickerInterval.X, FlickerInterval.Y);
		Mem->FlickerRemain = FlashSeconds;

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
	float Flash = 0.f; // 1이면 방금 번쩍, 0이면 어둠
	if (Mem->FlickerRemain > 0.f)
	{
		Mem->FlickerRemain = FMath::Max(0.f, Mem->FlickerRemain - DeltaSeconds);
		Flash = Mem->FlickerRemain / FlashSeconds;
		Scale = FMath::Lerp(Scale, 1.f, FlickerStrength * Flash);
	}
	ApplyWorldLightScale(Scale);

	// 껌뻑이는 순간: 보스가 보이고 흰 빛이 몸과 주변 바닥을 하얗게 밝혔다가 어둠으로 돌아간다
	if (Pawn)
	{
		if (bHideBoss)
		{
			Pawn->SetActorHiddenInGame(Flash <= 0.f);
		}
		if (UPointLightComponent* PL = Mem->BossLight.Get())
		{
			PlaceFlashLight(PL, Pawn, FlashLightForwardCm, FlashLightHeightCm);
			PL->SetIntensity(FlashLightIntensity * Flash);
		}
	}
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

	if (UDashAfterimageComponent* Ghost = Mem->Afterimage.Get())
	{
		Ghost->SetComponentTickEnabled(true);
	}
	if (!Mem->bRevealStarted)
	{
		const AAIController* Owner = OwnerComp.GetAIOwner();
		CallBossEvent(Owner ? Owner->GetPawn() : nullptr, TEXT("UltHideEnd")); // 중간에 끊겨도 걷기는 멈춘다
	}
	if (AActor* Eyes = Mem->EyeActor.Get())
	{
		Eyes->Destroy();
	}
	SetBossHittable(*Mem, nullptr, true);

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

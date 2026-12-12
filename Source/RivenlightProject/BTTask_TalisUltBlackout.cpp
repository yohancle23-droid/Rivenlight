#include "BTTask_TalisUltBlackout.h"

#include "AIController.h"
#include "BehaviorTree/BehaviorTreeComponent.h"
#include "BehaviorTree/BlackboardComponent.h"
#include "Animation/AnimInstance.h"
#include "Animation/AnimSequence.h"
#include "Camera/CameraComponent.h"
#include "Camera/CameraShakeBase.h"
#include "GameFramework/PlayerController.h"
#include "PerfectDodgeSubsystem.h"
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

		// ---- 나타난 뒤 급습 연타 ----
		int32 Strike = 0;
		float StrikeTime = 0.f;
		float GapLeft = 0.f;
		bool bHitDone = false;
		bool bDashShaken = false;
		bool bSecondUse = false; // 두 번째 발동(HP 20%)이면 뒤에서 덮친다
		FVector DashFrom = FVector::ZeroVector;
		FVector DashTo = FVector::ZeroVector;
		float FloorZ = 0.f;
		FVector PlayerAtStart = FVector::ZeroVector; // 빗나간 이유를 로그로 가리기 위한 값
		TWeakObjectPtr<UAnimInstance> Anim;
		TEnumAsByte<ERootMotionMode::Type> PrevRootMotion = ERootMotionMode::RootMotionFromMontagesOnly;
		bool bRootMotionChanged = false;
		TWeakObjectPtr<UCameraComponent> Camera;
		float BaseFov = 90.f;
		// 표(DT_System)에서 읽은 값
		float StartDist = 900.f;
		float StopDist = 170.f;
		float HitRange = 330.f;
		float HitDamage = 15.f;
		float ShakeScale = 3.f;
		float FovDelta = -15.f;
		float ComboLight = 0.4f;
		float GapSeconds = 0.3f;
	};

	// 연타 한 번. 첫 타의 동작은 BP(UltHideEnd)의 몽타주이고, 나머지는 여기서 클립을 바로 재생한다
	struct FStrike
	{
		const TCHAR* Clip;  // nullptr이면 BP가 이미 재생한 몽타주를 쓴다
		float ClipStart;    // 클립의 몇 초부터
		float Duration;     // 이 타가 차지하는 시간
		float HitAt;        // 이 타에서 몇 초에 맞는지
		float DashStart;    // 돌진 시작/끝
		float DashEnd;
		float Angle;        // 첫 발동: 카메라 정면 기준 튀어나오는 방향 (0=정면 멀리, 180=등 뒤)
		float AngleSecond;  // 두 번째 발동
	};
	const FStrike GStrikes[] = {
		{ nullptr, 0.f, 1.35f, 0.65f, 0.05f, 0.45f, 60.f, 180.f },
		{ TEXT("/Game/BrutalDoubleAxeSet/Animation/UE5/Combo02.Combo02"), 1.3f, 1.15f, 0.52f, 0.02f, 0.40f, -85.f, 90.f },
		{ TEXT("/Game/BrutalDoubleAxeSet/Animation/UE5/attack05.attack05"), 0.3f, 1.9f, 1.05f, 0.15f, 0.75f, 20.f, 180.f },
	};
	constexpr int32 GStrikeCount = UE_ARRAY_COUNT(GStrikes);

	void PlayShake(APawn* Pawn, float Scale)
	{
		APlayerController* PC = UGameplayStatics::GetPlayerController(Pawn, 0);
		UClass* Shake = LoadClass<UCameraShakeBase>(nullptr, TEXT("/Game/Characters/Enemies/TalisRibbon/CS_PlayerHit.CS_PlayerHit_C"));
		if (PC && Shake && Scale > 0.f)
		{
			PC->ClientStartCameraShake(Shake, Scale);
		}
	}

	// 플레이어 BP의 TakeDamage(DamageAmount)를 부른다. 극한 회피 중이면 맞지 않는다
	bool DamagePlayer(ACharacter* Player, float Damage)
	{
		if (!Player || !Player->CanBeDamaged())
		{
			return false;
		}
		if (const UPerfectDodgeSubsystem* Dodge = Player->GetWorld()->GetSubsystem<UPerfectDodgeSubsystem>())
		{
			if (Dodge->IsPerfectDodgeActive())
			{
				return false;
			}
		}
		UFunction* Fn = Player->FindFunction(TEXT("TakeDamage"));
		FDoubleProperty* Param = Fn && Fn->NumParms == 1 ? CastField<FDoubleProperty>(Fn->PropertyLink) : nullptr;
		if (!Param)
		{
			UE_LOG(LogUltBlackout, Warning, TEXT("[UltBlackout] 플레이어 TakeDamage(double)를 찾지 못함"));
			return false;
		}
		TArray<uint8> Buffer;
		Buffer.SetNumZeroed(Fn->ParmsSize);
		Param->SetPropertyValue_InContainer(Buffer.GetData(), Damage);
		Player->ProcessEvent(Fn, Buffer.GetData());
		return true;
	}

	// 한 타 시작: 플레이어에게서 먼 곳에 나타나 그 자리에서 곧장 달려든다. 목표는 시작할 때 정하고 따라가지 않는다(걸어서/대시로 피할 수 있게)
	void StartStrike(FUltBlackoutMemory& Mem, APawn* Pawn, int32 Index)
	{
		Mem.Strike = Index;
		Mem.StrikeTime = 0.f;
		Mem.GapLeft = 0.f;
		Mem.bHitDone = false;
		Mem.bDashShaken = false;
		const FStrike& S = GStrikes[Index];
		UWorld* World = Pawn->GetWorld();
		const APawn* Player = UGameplayStatics::GetPlayerPawn(Pawn, 0);
		if (!Player)
		{
			return;
		}
		const APlayerCameraManager* PCM = UGameplayStatics::GetPlayerCameraManager(Pawn, 0);
		const float CamYaw = PCM ? PCM->GetCameraRotation().Yaw : Player->GetActorRotation().Yaw;
		const FVector Dir = FRotator(0.f, CamYaw + (Mem.bSecondUse ? S.AngleSecond : S.Angle), 0.f).Vector();
		const FVector Center = Player->GetActorLocation();

		FVector From = Center + Dir * Mem.StartDist;
		FHitResult Wall;
		FCollisionQueryParams Params;
		Params.AddIgnoredActor(Pawn);
		Params.AddIgnoredActor(Player);
		if (World->LineTraceSingleByChannel(Wall, Center, From, ECC_WorldStatic, Params))
		{
			From = Wall.Location - Dir * 90.f; // 벽 너머에는 세우지 않는다
		}
		From.Z = Mem.FloorZ;
		FVector To = Center + Dir * Mem.StopDist;
		To.Z = Mem.FloorZ;
		Mem.PlayerAtStart = Center;
		Mem.DashFrom = From;
		Mem.DashTo = To;
		Pawn->SetActorLocationAndRotation(From, FRotator(0.f, (-Dir).Rotation().Yaw, 0.f), false, nullptr, ETeleportType::TeleportPhysics);
		Pawn->SetActorHiddenInGame(false);

		if (S.Clip)
		{
			UAnimSequence* Seq = LoadObject<UAnimSequence>(nullptr, S.Clip);
			if (Seq && Mem.Anim.IsValid())
			{
				Mem.Anim->PlaySlotAnimationAsDynamicMontage(Seq, TEXT("DefaultSlot"), 0.06f, 0.15f, 1.f, 1, -1.f, S.ClipStart);
			}
			else
			{
				UE_LOG(LogUltBlackout, Warning, TEXT("[UltBlackout] %d타 클립을 재생하지 못함"), Index + 1);
			}
		}
		UE_LOG(LogUltBlackout, Log, TEXT("[UltBlackout] %d타 시작, 거리 %.0f"), Index + 1, FVector::Dist2D(From, Center));
	}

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
	Mem->StartDist = Table(TEXT("ULT_START_DIST"), Mem->StartDist);
	Mem->StopDist = Table(TEXT("ULT_STOP_DIST"), Mem->StopDist);
	Mem->HitRange = Table(TEXT("ULT_HIT_RANGE"), Mem->HitRange);
	Mem->HitDamage = Table(TEXT("ULT_HIT_DAMAGE"), Mem->HitDamage);
	Mem->ShakeScale = Table(TEXT("ULT_SHAKE_SCALE"), Mem->ShakeScale);
	Mem->FovDelta = Table(TEXT("ULT_FOV_DELTA"), Mem->FovDelta);
	Mem->ComboLight = Table(TEXT("ULT_COMBO_LIGHT"), Mem->ComboLight);
	Mem->GapSeconds = FMath::Max(Table(TEXT("ULT_GAP_SECONDS"), Mem->GapSeconds), 0.05f);
	Mem->FloorZ = Pawn->GetActorLocation().Z;
	if (const UBlackboardComponent* BB = OwnerComp.GetBlackboardComponent())
	{
		Mem->bSecondUse = BB->GetValueAsInt(TEXT("UltCount")) >= 1;
	}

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
		// ---- 나타남: 먼 곳에서 흰 몸으로 튀어나와 3번 덮친다 ----
		if (!Pawn || !World)
		{
			FinishLatentTask(OwnerComp, EBTNodeResult::Succeeded);
			return;
		}
		if (!Mem->bRevealStarted)
		{
			Mem->bRevealStarted = true;
			ACharacter* Char = Cast<ACharacter>(Pawn);
			Mem->Anim = Char && Char->GetMesh() ? Char->GetMesh()->GetAnimInstance() : nullptr;
			if (UAnimInstance* Anim = Mem->Anim.Get())
			{
				// 이동은 코드가 한다. 동작에 들어 있는 전진은 버린다
				Mem->PrevRootMotion = Anim->RootMotionMode;
				Anim->SetRootMotionMode(ERootMotionMode::IgnoreRootMotion);
				Mem->bRootMotionChanged = true;
			}
			if (const APawn* Player = UGameplayStatics::GetPlayerPawn(Pawn, 0))
			{
				if (UCameraComponent* Cam = Player->FindComponentByClass<UCameraComponent>())
				{
					Mem->Camera = Cam;
					Mem->BaseFov = Cam->FieldOfView;
				}
			}
			CallBossEvent(Pawn, TEXT("UltHideEnd")); // 걷기를 멈추고 첫 타 몽타주를 재생한다
			SetBossHittable(*Mem, Pawn, true);
			// 안광 띠는 어둠 속에서만 쓴다. 남겨 두면 순간이동한 거리만큼 긴 선이 그어진다 (눈 자체는 남긴다)
			for (const TWeakObjectPtr<UStaticMeshComponent>& Eye : Mem->Eyes)
			{
				if (Eye.IsValid())
				{
					TArray<USceneComponent*> Children;
					Eye->GetChildrenComponents(false, Children);
					for (USceneComponent* Child : Children)
					{
						if (UNiagaraComponent* Trail = Cast<UNiagaraComponent>(Child))
						{
							Trail->DestroyComponent();
						}
					}
				}
			}
			if (UNiagaraComponent* Streak = Mem->StreakComp.Get())
			{
				Streak->DestroyComponent();
			}
			if (UParticleSystemComponent* Cloud = Mem->HideCloud.Get())
			{
				Cloud->DestroyComponent();
			}
			if (APlayerCameraManager* PCM = UGameplayStatics::GetPlayerCameraManager(World, 0))
			{
				PCM->StartCameraFade(DarkAlpha, 0.f, 0.12f, FLinearColor::Black, false, false);
			}
			StartStrike(*Mem, Pawn, 0);
		}

		if (Mem->GapLeft > 0.f)
		{
			// 타 사이: 잠깐 어두워졌다가 다른 방향에서 다시 나온다
			Mem->GapLeft -= DeltaSeconds;
			if (Mem->GapLeft <= 0.f)
			{
				if (APlayerCameraManager* PCM = UGameplayStatics::GetPlayerCameraManager(World, 0))
				{
					PCM->StartCameraFade(0.75f, 0.f, 0.1f, FLinearColor::Black, false, false);
				}
				StartStrike(*Mem, Pawn, Mem->Strike + 1);
			}
			return;
		}

		const FStrike& S = GStrikes[Mem->Strike];
		Mem->StrikeTime += DeltaSeconds;
		const float T = Mem->StrikeTime;
		const bool bLast = Mem->Strike >= GStrikeCount - 1;
		APawn* Player = UGameplayStatics::GetPlayerPawn(Pawn, 0);

		// 돌진: 처음에는 느리고 끝에서 확 빨라진다
		if (T >= S.DashStart && T <= S.DashEnd + DeltaSeconds)
		{
			const float A = FMath::Clamp((T - S.DashStart) / (S.DashEnd - S.DashStart), 0.f, 1.f);
			Pawn->SetActorLocation(FMath::Lerp(Mem->DashFrom, Mem->DashTo, FMath::Pow(A, 1.7f)), false, nullptr, ETeleportType::TeleportPhysics);
			Pawn->SetActorRotation(FRotator(0.f, (Mem->DashTo - Mem->DashFrom).Rotation().Yaw, 0.f));
			if (!Mem->bDashShaken)
			{
				Mem->bDashShaken = true;
				PlayShake(Pawn, Mem->ShakeScale * 0.4f);
			}
		}

		if (!Mem->bHitDone && T >= S.HitAt)
		{
			Mem->bHitDone = true;
			PlayShake(Pawn, Mem->ShakeScale);
			const float Dist = Player ? FVector::Dist2D(Player->GetActorLocation(), Pawn->GetActorLocation()) : -1.f;
			const bool bHit = Player && Dist <= Mem->HitRange && DamagePlayer(Cast<ACharacter>(Player), Mem->HitDamage);
			UE_LOG(LogUltBlackout, Log, TEXT("[UltBlackout] %d타 %s (거리 %.0f)"), Mem->Strike + 1, bHit ? TEXT("맞음") : TEXT("빗나감"), Dist);
			if (!bHit && Player)
			{
				UE_LOG(LogUltBlackout, Log, TEXT("[UltBlackout]   플레이어가 움직인 거리 %.0f, 보스가 목표에서 벗어난 거리 %.0f"),
					FVector::Dist2D(Player->GetActorLocation(), Mem->PlayerAtStart), FVector::Dist2D(Pawn->GetActorLocation(), Mem->DashTo));
			}
		}

		// 맵 조명: 나타나는 순간 치솟았다가 연타 동안은 어둡게 유지하고, 마지막 타 뒤에 원래대로
		const float Tail = bLast ? FMath::Max(T - S.Duration, 0.f) : 0.f;
		float Scale = Mem->ComboLight;
		if (Mem->Strike == 0 && T < 0.45f)
		{
			Scale = T < 0.12f ? FMath::Lerp(WorldLightScale, FloodPeak, T / 0.12f) : FMath::Lerp(FloodPeak, Mem->ComboLight, (T - 0.12f) / 0.33f);
		}
		if (Tail > 0.f)
		{
			Scale = FMath::Lerp(Mem->ComboLight, 1.f, FMath::Clamp(Tail / RevealSeconds, 0.f, 1.f));
		}
		ApplyWorldLightScale(Scale);

		// 흰 몸: 타가 시작될 때 가장 밝고 30%까지 잦아든다
		if (UPointLightComponent* PL = Mem->BossLight.Get())
		{
			PlaceFlashLight(PL, Pawn, FlashLightForwardCm, FlashLightHeightCm);
			const float Fall = FMath::Clamp((T - RevealLightHoldSeconds) / FMath::Max(S.Duration - RevealLightHoldSeconds, 0.1f), 0.f, 1.f);
			const float Fade = 1.f - FMath::Clamp(Tail / RevealSeconds, 0.f, 1.f);
			PL->SetIntensity(RevealLightIntensity * FMath::Lerp(1.f, 0.3f, Fall) * Fade);
		}

		// 시야각을 좁혀 당겨 보이게 하고, 마지막에 되돌린다
		if (UCameraComponent* Cam = Mem->Camera.Get())
		{
			const float Target = Tail > 0.f ? Mem->BaseFov : Mem->BaseFov + Mem->FovDelta;
			Cam->SetFieldOfView(FMath::FInterpTo(Cam->FieldOfView, Target, DeltaSeconds, Tail > 0.f ? 6.f : 12.f));
		}

		if (!bLast && T >= S.Duration)
		{
			Mem->GapLeft = Mem->GapSeconds;
			Pawn->SetActorHiddenInGame(true);
			if (APlayerCameraManager* PCM = UGameplayStatics::GetPlayerCameraManager(World, 0))
			{
				PCM->StartCameraFade(0.f, 0.75f, Mem->GapSeconds * 0.6f, FLinearColor::Black, false, true);
			}
		}
		else if (bLast && Tail >= RevealSeconds)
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
		const ACharacter* Char = Owner ? Cast<ACharacter>(Owner->GetPawn()) : nullptr;
		if (UAnimInstance* Anim = Char && Char->GetMesh() ? Char->GetMesh()->GetAnimInstance() : nullptr)
		{
			Anim->Montage_Stop(0.1f); // UltHideEnd가 틀어 버린 첫 타 몽타주를 끈다
		}
	}
	if (UAnimInstance* Anim = Mem->Anim.Get())
	{
		if (Mem->bRootMotionChanged)
		{
			Anim->SetRootMotionMode(Mem->PrevRootMotion);
		}
		if (FCString::Strcmp(Why, TEXT("정상 종료")) != 0)
		{
			Anim->Montage_Stop(0.2f);
		}
	}
	if (UCameraComponent* Cam = Mem->Camera.Get())
	{
		Cam->SetFieldOfView(Mem->BaseFov);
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

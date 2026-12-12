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
#include "Components/CapsuleComponent.h"
#include "TimerManager.h"
#include "Components/AudioComponent.h"
#include "Sound/SoundBase.h"
#include "Sound/SoundWave.h"
#include "Animation/Skeleton.h"
#include "Engine/SkeletalMesh.h"
#include "RivenSoundSubsystem.h"
#include "Components/BoxComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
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
#include "HAL/IConsoleManager.h"

// 화면 글씨는 콘솔의 rl.ScreenDebug 1 일 때만 보인다 (기본 꺼짐, 출력 로그에는 남음)
namespace RivenMusic { void SetHold(bool bNewHold); void SetBoost(float NewBoost); } // RivenSoundSubsystem.cpp

static bool IsUltScreenDebugOn()
{
	const IConsoleVariable* V = IConsoleManager::Get().FindConsoleVariable(TEXT("rl.ScreenDebug"));
	return V && V->GetBool();
}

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
		TWeakObjectPtr<UNiagaraComponent> WeaponTrails[2]; // 휘두르는 동안만 켜는 양손 도끼 트레일
		bool bTrailStarted = false;
		bool bTrailStopped = false;
		int32 bUseTrail = 1;
		float StunSeconds = 1.5f; // 3타에 맞으면 기절하는 시간 (0=끔)
		float StunSway = 9.f;     // 기절 중 비틀거리는 각도
		float RainHeight = 500.f; // 플레이어 위 몇 cm에서 비를 뿌리는지
		TWeakObjectPtr<UNiagaraComponent> Rain;
		TWeakObjectPtr<UAudioComponent> RainSound;
		TWeakObjectPtr<UAudioComponent> DroneSound; // 스킬 내내 깔리는 긴장음
		float ThunderVolume = 1.f; // 번쩍일 때 천둥
		float DebrisSound = 1.f;   // 내려찍을 때 돌 파편 소리
		float GrowlVolume = 1.f;   // 첫 달려들기 때 으르렁
		TWeakObjectPtr<UAudioComponent> MoodSound; // 폭풍우 위에 겹치는 무드 비
		float SoundVolume = 1.f;  // 연타 효과음 크기 (0=끔)
		float SmokeScale = 1.5f;  // 내려찍을 때 피어오르는 흙먼지
		int32 DustRing = 7;       // 둘레에 퍼지는 먼지 덩이 수
		float DustRadius = 230.f; // 먼지가 퍼지는 반지름
		float BaseFov = 90.f;
		// 표(DT_System)에서 읽은 값
		float StartDist = 900.f;
		float BackDist = 220.f;   // 두 번째 발동의 1타: 플레이어 바로 뒤에 나타나는 거리
		bool bCameraIgnored = false; // 바로 뒤에 설 때 보스가 카메라를 밀지 않게 잠깐 끈 상태
		TEnumAsByte<ECollisionResponse> PrevCapsuleCamera = ECR_Block;
		TEnumAsByte<ECollisionResponse> PrevMeshCamera = ECR_Block;
		float StopDist = 170.f;
		float HitRange = 330.f;
		float HitDamage = 15.f;
		float ShakeScale = 3.f;
		float FovDelta = -15.f;
		float ComboLight = 0.4f;
		float GapSeconds = 0.3f;
		float LeapTilt = 55.f;   // 도약할 때 몸을 앞으로 눕히는 각도
		float LeapHeight = 70.f; // 도약할 때 몸을 띄우는 높이 (기획서 0.7m)
		float HitFxScale = 1.5f; // 맞았을 때 불꽃 크기
		float ShockScale = 1.5f; // 내려찍기 바닥 충격파 크기
		float DebrisScale = 1.f; // 내려찍기 돌 파편 크기
		float DashSeconds = 0.2f; // 달려드는 데 걸리는 시간 (짧을수록 빠름)
		int32 FinishMotion = 1;  // 마지막 타 동작 번호
		int32 RockCount = 14;    // 내려찍을 때 튀는 돌덩이 수
		float RockScale = 2.5f;  // 돌덩이 크기 (1 = 약 13cm)
		float HitStop = 0.08f;   // 내려찍는 순간 화면이 멈추는 시간
		int32 SlamFx = 1;        // 내려찍기 FX 번호 (0=끔)
		float SlamScale = 1.f;
		int32 SwingFx = 1;       // 휘두르기 참격 번호 (0=끔)
		float SwingScale = 2.f;
		float SwingYaw = 0.f;    // 참격 방향 보정
		float SwingRoll = 0.f;   // 참격 기울기 보정
		int32 EntryFx = 1;       // 처음 덮칠 때의 보라 고리 번호 (0=끔)
		float EntryScale = 1.f;
		TWeakObjectPtr<USkeletalMeshComponent> Mesh;
		FVector MeshBaseLoc = FVector::ZeroVector;
		FQuat MeshBaseRot = FQuat::Identity;
	};

	// 연타 한 번. 첫 타의 동작은 BP(UltHideEnd)의 몽타주이고, 나머지는 여기서 클립을 바로 재생한다
	struct FStrike
	{
		const TCHAR* Clip = nullptr; // nullptr이면 BP가 이미 재생한 몽타주를 쓴다
		float ClipStart = 0.f;       // 클립의 몇 초부터
		float Duration = 1.f;        // 이 타가 차지하는 시간
		float HitAt = 0.f;           // 이 타에서 몇 초에 맞는지
		float DashStart = 0.f;       // 돌진 시작/끝
		float DashEnd = 0.f;
		float Angle = 0.f;           // 첫 발동: 카메라 정면 기준 튀어나오는 방향 (0=정면 멀리, 180=등 뒤)
		float AngleSecond = 0.f;     // 두 번째 발동
		float Lean = 0.f;            // 도약할 때 눕히는 정도 (0~1)
	};
	constexpr int32 GStrikeCount = 3;

	// 타격 시점은 "돌진이 끝난 직후"로 맞춘다. 클립은 도끼가 가장 빠르게 지나가는 시각(Swing)이 타격 시점에 오도록 앞을 잘라 재생한다
	FStrike GetStrike(const FUltBlackoutMemory& Mem, int32 Index)
	{
		FStrike S;
		float Swing = 0.f;
		if (Index == 0)
		{
			// 첫 타는 BP 몽타주(Combo04 2.17초부터). 두 번째 휘두름이 0.63초에 온다
			S.DashStart = 0.58f - Mem.DashSeconds;
			S.Duration = 1.2f;
			S.Angle = 0.f;
			S.AngleSecond = 180.f;
			S.Lean = 1.f;
		}
		else if (Index == 1)
		{
			S.Clip = TEXT("/Game/BrutalDoubleAxeSet/Animation/UE5/Combo02.Combo02");
			Swing = 1.8f;
			S.DashStart = 0.2f;
			S.Duration = 1.1f;
			S.Angle = -30.f;
			S.AngleSecond = 45.f;
			S.Lean = 1.f;
		}
		else
		{
			// 마지막 타: 머리 위에서 내려찍는 동작. ULT_FINISH_MOTION으로 고른다
			if (Mem.FinishMotion == 2)
			{
				S.Clip = TEXT("/Game/BrutalDoubleAxeSet/Animation/UE5/Combo03.Combo03");
				Swing = 0.9f;
			}
			else if (Mem.FinishMotion == 3)
			{
				S.Clip = TEXT("/Game/BrutalDoubleAxeSet/Animation/UE5/attack02.attack02");
				Swing = 0.8f;
			}
			else
			{
				S.Clip = TEXT("/Game/BrutalDoubleAxeSet/Animation/UE5/Combo01.Combo01");
				Swing = 1.1f;
			}
			S.DashStart = 0.35f;
			S.Duration = 1.5f;
			S.Angle = 0.f;
			S.AngleSecond = 0.f;
			S.Lean = 0.6f;
		}
		S.DashEnd = S.DashStart + Mem.DashSeconds;
		S.HitAt = S.DashEnd + 0.05f;
		S.ClipStart = FMath::Max(Swing - S.HitAt, 0.f);
		return S;
	}

	// 몸(메시)만 골반 높이를 중심으로 앞으로 눕히고 띄운다. 캡슐과 판정은 그대로 둔다. Weight 0이면 원래 자세
	void SetLean(const FUltBlackoutMemory& Mem, float Weight)
	{
		USkeletalMeshComponent* Mesh = Mem.Mesh.Get();
		if (!Mesh)
		{
			return;
		}
		const FQuat Tilt = FRotator(-Mem.LeapTilt * Weight, 0.f, 0.f).Quaternion();
		const FVector Pelvis(0.f, 0.f, 95.f * Mesh->GetRelativeScale3D().Z);
		const FVector Loc = Mem.MeshBaseLoc + Pelvis - Tilt.RotateVector(Pelvis) + FVector(0.f, 0.f, Mem.LeapHeight * Weight);
		Mesh->SetRelativeLocationAndRotation(Loc, Tilt * Mem.MeshBaseRot);
	}

	// 한 번만 터지는 FX가 혹시 반복되는 에셋이어도 남지 않게 2초 뒤 지운다
	void RemoveLater(UWorld* World, USceneComponent* Comp, float Delay = 2.f)
	{
		if (World && Comp)
		{
			FTimerHandle Handle;
			World->GetTimerManager().SetTimer(Handle, FTimerDelegate::CreateWeakLambda(Comp, [Comp]() { Comp->DestroyComponent(); }), Delay, false);
		}
	}

	// 맞은 자리의 불꽃과 붉은 섬광 (보스 모션과 같은 에셋 팩)
	void SpawnHitFx(UWorld* World, const FVector& Location, float Scale)
	{
		if (Scale <= 0.f)
		{
			return;
		}
		for (const TCHAR* Path : { TEXT("/Game/BrutalDoubleAxeSet/demo/FX/P_HitSparks.P_HitSparks"), TEXT("/Game/BrutalDoubleAxeSet/demo/FX/P_HitFlash_Red.P_HitFlash_Red") })
		{
			if (UParticleSystem* Fx = LoadObject<UParticleSystem>(nullptr, Path))
			{
				RemoveLater(World, UGameplayStatics::SpawnEmitterAtLocation(World, Fx, Location, FRotator::ZeroRotator, FVector(Scale), true));
			}
			else
			{
				UE_LOG(LogUltBlackout, Warning, TEXT("[UltBlackout] 타격 FX를 불러오지 못함: %s"), Path);
			}
		}
	}

	// 마지막 내려찍기의 바닥 충격파. 맞든 빗나가든 터진다
	void SpawnShockWave(APawn* Pawn, float Scale)
	{
		if (Scale <= 0.f)
		{
			return;
		}
		UNiagaraSystem* Fx = LoadObject<UNiagaraSystem>(nullptr, TEXT("/Game/BrutalDoubleAxeSet/demo/FX/NS_ShockWave.NS_ShockWave"));
		if (!Fx)
		{
			UE_LOG(LogUltBlackout, Warning, TEXT("[UltBlackout] NS_ShockWave를 불러오지 못함"));
			return;
		}
		const ACharacter* Char = Cast<ACharacter>(Pawn);
		const float Half = Char ? Char->GetCapsuleComponent()->GetScaledCapsuleHalfHeight() : 90.f;
		RemoveLater(Pawn->GetWorld(), UNiagaraFunctionLibrary::SpawnSystemAtLocation(Pawn->GetWorld(), Fx,
			Pawn->GetActorLocation() - FVector(0.f, 0.f, Half), FRotator::ZeroRotator, FVector(Scale)));
	}

	// 내려찍은 자리에서 돌 파편이 튄다
	void SpawnDebris(APawn* Pawn, float Scale)
	{
		UParticleSystem* Fx = Scale > 0.f ? LoadObject<UParticleSystem>(nullptr,
			TEXT("/Game/Realistic_Starter_VFX_Pack_Vol2/Particles/Destruction/P_Destruction_Concrete.P_Destruction_Concrete")) : nullptr;
		if (!Fx)
		{
			return;
		}
		const ACharacter* Char = Cast<ACharacter>(Pawn);
		const float Half = Char ? Char->GetCapsuleComponent()->GetScaledCapsuleHalfHeight() : 90.f;
		const FVector At = Pawn->GetActorLocation() + Pawn->GetActorForwardVector() * 110.f - FVector(0.f, 0.f, Half);
		RemoveLater(Pawn->GetWorld(), UGameplayStatics::SpawnEmitterAtLocation(Pawn->GetWorld(), Fx, At, FRotator::ZeroRotator, FVector(Scale), true));
	}

	// 내려찍은 자리에서 돌덩이가 튀어 오른다. 돌 메시에는 충돌체가 없어서 보이지 않는 상자를 씌워 물리로 날린다
	void SpawnRocks(APawn* Pawn, int32 Count, float Scale)
	{
		UStaticMesh* Mesh = Count > 0 && Scale > 0.f ? LoadObject<UStaticMesh>(nullptr, TEXT("/Game/NiagaraExamples/StaticMesh/S_Rock_shopk.S_Rock_shopk")) : nullptr;
		if (!Mesh)
		{
			return;
		}
		const ACharacter* Char = Cast<ACharacter>(Pawn);
		const float Half = Char ? Char->GetCapsuleComponent()->GetScaledCapsuleHalfHeight() : 90.f;
		const FVector Center = Pawn->GetActorLocation() + Pawn->GetActorForwardVector() * 120.f - FVector(0.f, 0.f, Half);
		const FBoxSphereBounds Bounds = Mesh->GetBounds();

		for (int32 i = 0; i < Count; ++i)
		{
			const FVector Out = FRotator(0.f, 360.f * i / Count + FMath::FRandRange(-20.f, 20.f), 0.f).Vector();
			const float Size = Scale * FMath::FRandRange(0.6f, 1.6f);
			const FVector Extent = (Bounds.BoxExtent * Size).ComponentMax(FVector(3.f));
			const FVector At = Center + Out * FMath::FRandRange(30.f, 90.f) + FVector(0.f, 0.f, Extent.Z + 8.f);

			FActorSpawnParameters Params;
			Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
			AActor* Rock = Pawn->GetWorld()->SpawnActor<AActor>(AActor::StaticClass(), FTransform::Identity, Params);
			if (!Rock)
			{
				continue;
			}
			UBoxComponent* Box = NewObject<UBoxComponent>(Rock);
			Box->SetBoxExtent(Extent * 0.8f);
			Box->SetWorldLocationAndRotation(At, FRotator(FMath::FRandRange(0.f, 360.f), FMath::FRandRange(0.f, 360.f), 0.f));
			// 바닥과만 부딪친다. 플레이어와 카메라는 밀지 않는다
			Box->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
			Box->SetCollisionObjectType(ECC_WorldDynamic);
			Box->SetCollisionResponseToAllChannels(ECR_Ignore);
			Box->SetCollisionResponseToChannel(ECC_WorldStatic, ECR_Block);
			Rock->SetRootComponent(Box);
			Box->RegisterComponent();

			UStaticMeshComponent* Visual = NewObject<UStaticMeshComponent>(Rock);
			Visual->SetStaticMesh(Mesh);
			Visual->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			Visual->SetupAttachment(Box);
			Visual->SetRelativeScale3D(FVector(Size));
			Visual->SetRelativeLocation(-Bounds.Origin * Size);
			Visual->RegisterComponent();

			Box->SetSimulatePhysics(true);
			Box->SetAngularDamping(1.f);
			Box->SetPhysicsLinearVelocity(Out * FMath::FRandRange(180.f, 520.f) + FVector(0.f, 0.f, FMath::FRandRange(350.f, 750.f)));
			Box->SetPhysicsAngularVelocityInDegrees(FMath::VRand() * FMath::FRandRange(200.f, 700.f));
			Rock->SetLifeSpan(FMath::FRandRange(1.6f, 2.4f));
		}
	}

	// 내려찍는 순간 게임을 아주 잠깐 멈춘다
	void HitStop(UWorld* World, float Seconds)
	{
		if (!World || Seconds <= 0.f)
		{
			return;
		}
		constexpr float Slow = 0.05f;
		UGameplayStatics::SetGlobalTimeDilation(World, Slow);
		// 타이머도 느려진 시간으로 흐르므로 대기 시간에 배율을 곱한다
		FTimerHandle Handle;
		World->GetTimerManager().SetTimer(Handle, FTimerDelegate::CreateWeakLambda(World, [World]() { UGameplayStatics::SetGlobalTimeDilation(World, 1.f); }), Seconds * Slow, false);
	}

	// 받은 팩의 FX를 번호로 골라 터뜨린다. 번호는 표에서 바꾼다
	UNiagaraComponent* SpawnPackFx(UWorld* World, const TCHAR* Path, const FVector& At, const FRotator& Rot, float Scale)
	{
		UNiagaraSystem* Fx = Scale > 0.f ? LoadObject<UNiagaraSystem>(nullptr, Path) : nullptr;
		if (!Fx)
		{
			UE_LOG(LogUltBlackout, Warning, TEXT("[UltBlackout] FX를 불러오지 못함: %s"), Path);
			return nullptr;
		}
		UNiagaraComponent* Comp = UNiagaraFunctionLibrary::SpawnSystemAtLocation(World, Fx, At, Rot, FVector(Scale));
		RemoveLater(World, Comp);
		return Comp;
	}

	FVector GroundPoint(APawn* Pawn, float Forward)
	{
		const ACharacter* Char = Cast<ACharacter>(Pawn);
		const float Half = Char ? Char->GetCapsuleComponent()->GetScaledCapsuleHalfHeight() : 90.f;
		return Pawn->GetActorLocation() + Pawn->GetActorForwardVector() * Forward - FVector(0.f, 0.f, Half - 4.f);
	}

	// 내려찍기: Free Magic 팩의 바위가 솟는 계열
	void SpawnSlamFx(APawn* Pawn, int32 Index, float Scale)
	{
		static const TCHAR* Paths[] = {
			TEXT("/Game/Free_Magic/VFX_Niagara/NS_Free_Magic_Attack1.NS_Free_Magic_Attack1"),
			TEXT("/Game/Free_Magic/VFX_Niagara/NS_Free_Magic_Area1.NS_Free_Magic_Area1"),
			TEXT("/Game/Free_Magic/VFX_Niagara/NS_Free_Magic_Hit2.NS_Free_Magic_Hit2") };
		if (Index >= 1 && Index <= static_cast<int32>(UE_ARRAY_COUNT(Paths)))
		{
			SpawnPackFx(Pawn->GetWorld(), Paths[Index - 1], GroundPoint(Pawn, 120.f), Pawn->GetActorRotation(), Scale);
		}
	}

	// 휘두르기: Mixed VFX의 참격 (적중 불꽃이 빠진 OnlySlash)
	void SpawnSwingFx(APawn* Pawn, int32 Index, float Scale, float Yaw, float Roll)
	{
		static const TCHAR* Names[] = { TEXT("VampireSlash"), TEXT("GalaxySlash"), TEXT("FireSlash"), TEXT("LightningSlash"), TEXT("HolySlash") };
		if (Index >= 1 && Index <= static_cast<int32>(UE_ARRAY_COUNT(Names)))
		{
			const FString Name = FString::Printf(TEXT("NS_%s_OnlySlash"), Names[Index - 1]);
			const FString Path = FString::Printf(TEXT("/Game/MixedVFX/Particles/Slashes/SeparateParts/Slashes/%s.%s"), *Name, *Name);
			const FRotator Rot(0.f, Pawn->GetActorRotation().Yaw + Yaw, Roll);
			SpawnPackFx(Pawn->GetWorld(), *Path, Pawn->GetActorLocation() + Pawn->GetActorForwardVector() * 60.f, Rot, Scale);
		}
	}

	// 처음 덮치는 순간의 고리. 기획서 색(보라)으로 칠한다
	void SpawnEntryFx(APawn* Pawn, int32 Index, float Scale)
	{
		static const TCHAR* Paths[] = {
			TEXT("/Game/Free_Magic/VFX_Niagara/NS_Free_Magic_Area2.NS_Free_Magic_Area2"),
			TEXT("/Game/Free_Magic/VFX_Niagara/NS_Free_Magic_Circle1.NS_Free_Magic_Circle1"),
			TEXT("/Game/Free_Magic/VFX_Niagara/NS_Free_Magic_Buff.NS_Free_Magic_Buff") };
		if (Index < 1 || Index > static_cast<int32>(UE_ARRAY_COUNT(Paths)))
		{
			return;
		}
		if (UNiagaraComponent* Comp = SpawnPackFx(Pawn->GetWorld(), Paths[Index - 1], GroundPoint(Pawn, 0.f), Pawn->GetActorRotation(), Scale))
		{
			const FLinearColor Purple(3.f, 0.3f, 8.f, 1.f);
			for (const TCHAR* Param : { TEXT("User.Color_Mesh1"), TEXT("User.Color_Mesh2"), TEXT("User.Color_Sparks1"), TEXT("User.Color_Trace"), TEXT("User.Color_Wave") })
			{
				Comp->SetVariableLinearColor(Param, Purple);
			}
			Comp->SetVariableLinearColor(TEXT("User.Color_Smoke"), FLinearColor(0.08f, 0.f, 0.15f, 1.f));
		}
	}

	// 내려찍은 자리에서 흙먼지가 옆으로 넓게 퍼진다: 가운데 한 덩이 + 둘레에 여러 덩이
	void SpawnSmoke(APawn* Pawn, float Scale, int32 RingCount, float Radius)
	{
		UParticleSystem* Fx = Scale > 0.f ? LoadObject<UParticleSystem>(nullptr,
			TEXT("/Game/Realistic_Starter_VFX_Pack_Vol2/Particles/Explosion/P_Explosion_Smoke.P_Explosion_Smoke")) : nullptr;
		if (!Fx)
		{
			return;
		}
		const FVector Center = GroundPoint(Pawn, 110.f);
		for (int32 i = 0; i <= RingCount; ++i)
		{
			const bool bCenter = i == 0;
			const FVector Out = bCenter ? FVector::ZeroVector : FRotator(0.f, 360.f * i / RingCount + FMath::FRandRange(-15.f, 15.f), 0.f).Vector();
			const float Size = Scale * (bCenter ? 1.2f : FMath::FRandRange(0.7f, 1.f));
			UParticleSystemComponent* Comp = UGameplayStatics::SpawnEmitterAtLocation(Pawn->GetWorld(), Fx, Center + Out * Radius, FRotator::ZeroRotator, FVector(Size), true);
			if (Comp)
			{
				// 계속 피어오르는 연기여도 0.4초 뒤에는 새로 내지 않고, 남은 연기는 자연스럽게 사라진다
				FTimerHandle Handle;
				Pawn->GetWorld()->GetTimerManager().SetTimer(Handle, FTimerDelegate::CreateWeakLambda(Comp, [Comp]() { Comp->DeactivateSystem(); }), 0.4f, false);
				RemoveLater(Pawn->GetWorld(), Comp, 5.f);
			}
		}
	}

	// 일반 공격 몽타주(MM_Talis_NormalAttack)의 트레일과 같은 에셋·손 위치. 암막 연타는 클립만 재생해서 따로 붙여야 한다
	void StartWeaponTrails(FUltBlackoutMemory& Mem, APawn* Pawn)
	{
		const ACharacter* Char = Cast<ACharacter>(Pawn);
		UNiagaraSystem* Fx = Mem.bUseTrail && Char ? LoadObject<UNiagaraSystem>(nullptr,
			TEXT("/Game/Characters/Enemies/TalisRibbon/FX/NS_Trail_03_Boss.NS_Trail_03_Boss")) : nullptr;
		if (!Fx)
		{
			return;
		}
		Mem.WeaponTrails[0] = UNiagaraFunctionLibrary::SpawnSystemAttached(Fx, Char->GetMesh(), TEXT("hand_l"),
			FVector(-8.78f, 20.95f, -52.47f), FRotator(3.96f, 40.52f, 90.53f), EAttachLocation::KeepRelativeOffset, false);
		Mem.WeaponTrails[1] = UNiagaraFunctionLibrary::SpawnSystemAttached(Fx, Char->GetMesh(), TEXT("hand_r"),
			FVector(25.05f, -16.04f, 49.92f), FRotator(10.70f, 62.93f, 262.40f), EAttachLocation::KeepRelativeOffset, false);
	}

	// bNow: 순간이동하기 전에는 바로 지운다 (남겨 두면 긴 띠가 화면을 가로지른다)
	void StopWeaponTrails(FUltBlackoutMemory& Mem, bool bNow)
	{
		for (TWeakObjectPtr<UNiagaraComponent>& Trail : Mem.WeaponTrails)
		{
			if (UNiagaraComponent* Comp = Trail.Get())
			{
				if (bNow)
				{
					Comp->DestroyComponent();
				}
				else
				{
					Comp->Deactivate();
					RemoveLater(Comp->GetWorld(), Comp);
				}
			}
			if (bNow)
			{
				Trail.Reset();
			}
		}
	}

	// 3타에 맞으면 기절: 조작을 막고, 크게 휘청이는 동작을 튼 뒤 몸을 비틀거리게 한다. 시간이 지나면 스스로 풀린다
	void StunPlayer(ACharacter* Player, float Seconds, float SwayDeg)
	{
		APlayerController* PC = Player ? Cast<APlayerController>(Player->GetController()) : nullptr;
		if (!PC || Seconds <= 0.f)
		{
			UE_LOG(LogUltBlackout, Log, TEXT("[UltBlackout] 기절 생략: 컨트롤러 %s, 기절 시간 %.1f"), PC ? TEXT("있음") : TEXT("없음"), Seconds);
			return;
		}
		USkeletalMeshComponent* Mesh = Player->GetMesh();
		UAnimInstance* Anim = Mesh ? Mesh->GetAnimInstance() : nullptr;
		if (!Anim || !Mesh->GetSkeletalMeshAsset())
		{
			UE_LOG(LogUltBlackout, Warning, TEXT("[UltBlackout] 기절: 플레이어 메시나 애니메이션을 찾지 못함"));
			return;
		}
		Player->DisableInput(PC);
		if (UCharacterMovementComponent* Move = Player->GetCharacterMovement())
		{
			Move->StopMovementImmediately();
		}
		// 어지러워 비틀거리는 동작(Mixamo Dizzy Idle)을 우선 쓰고, 없으면 도끼 팩의 휘청이는 동작으로 대신한다
		UAnimSequence* Seq = LoadObject<UAnimSequence>(nullptr, TEXT("/Game/Characters/Dizzy/Anim_Dizzy.Anim_Dizzy"));
		const bool bDizzy = Seq != nullptr;
		if (!bDizzy)
		{
			Seq = LoadObject<UAnimSequence>(nullptr, TEXT("/Game/BrutalDoubleAxeSet/Animation/UE5/hit_heavy_front.hit_heavy_front"));
		}
		if (Seq)
		{
			// 스켈레톤 파일이 다른 동작은 실행 중에만 호환으로 등록한다 (에셋은 저장하지 않는다)
			if (USkeleton* Skeleton = Mesh->GetSkeletalMeshAsset()->GetSkeleton())
			{
				if (Skeleton != Seq->GetSkeleton())
				{
					Skeleton->AddCompatibleSkeleton(Seq->GetSkeleton());
				}
			}
			Anim->Montage_Stop(0.05f);
			const float Rate = bDizzy ? 1.f : FMath::Clamp(Seq->GetPlayLength() / Seconds, 0.4f, 1.f);
			const int32 Loops = bDizzy ? FMath::Max(1, FMath::CeilToInt32(Seconds / FMath::Max(Seq->GetPlayLength(), 0.1f))) : 1;
			if (!Anim->PlaySlotAnimationAsDynamicMontage(Seq, TEXT("DefaultSlot"), 0.12f, 0.25f, Rate, Loops))
			{
				UE_LOG(LogUltBlackout, Warning, TEXT("[UltBlackout] 기절 동작을 재생하지 못함"));
			}
			UE_LOG(LogUltBlackout, Log, TEXT("[UltBlackout] 기절 동작: %s"), *Seq->GetName());
		}
		UE_LOG(LogUltBlackout, Log, TEXT("[UltBlackout] 플레이어 기절 %.1f초"), Seconds);

		UWorld* World = Player->GetWorld();
		const FRotator BaseRot = Mesh->GetRelativeRotation();
		const double Start = World->GetTimeSeconds();
		const TWeakObjectPtr<APlayerController> WeakPC(PC);
		const TSharedRef<FTimerHandle> Handle = MakeShared<FTimerHandle>();
		World->GetTimerManager().SetTimer(*Handle, FTimerDelegate::CreateWeakLambda(Player, [Player, Mesh, World, WeakPC, Handle, BaseRot, Start, Seconds, SwayDeg]()
		{
			const float T = static_cast<float>(World->GetTimeSeconds() - Start);
			if (T >= Seconds)
			{
				Mesh->SetRelativeRotation(BaseRot);
				if (UAnimInstance* Playing = Mesh->GetAnimInstance())
				{
					Playing->StopSlotAnimation(0.25f, TEXT("DefaultSlot"));
				}
				if (APlayerController* Controller = WeakPC.Get())
				{
					Player->EnableInput(Controller);
				}
				World->GetTimerManager().ClearTimer(*Handle);
				return;
			}
			// 메시 원점이 발이라 발을 기준으로 좌우·앞뒤로 흔들린다. 처음과 끝은 부드럽게
			const float W = SwayDeg * FMath::Clamp(T / 0.25f, 0.f, 1.f) * FMath::Clamp((Seconds - T) / 0.3f, 0.f, 1.f);
			const FRotator Sway(FMath::Cos(T * 2.f * PI * 1.1f) * W * 0.6f, 0.f, FMath::Sin(T * 2.f * PI * 1.1f) * W);
			Mesh->SetRelativeRotation(Sway.Quaternion() * BaseRot.Quaternion());
		}), 0.016f, true);
	}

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
		StopWeaponTrails(Mem, true);
		Mem.bTrailStarted = false;
		Mem.bTrailStopped = false;
		const FStrike S = GetStrike(Mem, Index);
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

		const bool bBehind = Mem.bSecondUse && Index == 0;
		if (ACharacter* Boss = Cast<ACharacter>(Pawn))
		{
			if (bBehind && !Mem.bCameraIgnored)
			{
				Mem.PrevCapsuleCamera = Boss->GetCapsuleComponent()->GetCollisionResponseToChannel(ECC_Camera);
				Mem.PrevMeshCamera = Boss->GetMesh()->GetCollisionResponseToChannel(ECC_Camera);
				Boss->GetCapsuleComponent()->SetCollisionResponseToChannel(ECC_Camera, ECR_Ignore);
				Boss->GetMesh()->SetCollisionResponseToChannel(ECC_Camera, ECR_Ignore);
				Mem.bCameraIgnored = true;
			}
			else if (!bBehind && Mem.bCameraIgnored)
			{
				Boss->GetCapsuleComponent()->SetCollisionResponseToChannel(ECC_Camera, Mem.PrevCapsuleCamera);
				Boss->GetMesh()->SetCollisionResponseToChannel(ECC_Camera, Mem.PrevMeshCamera);
				Mem.bCameraIgnored = false;
			}
		}
		FVector From = Center + Dir * (bBehind ? Mem.BackDist : Mem.StartDist);
		FHitResult Wall;
		FCollisionQueryParams Params;
		Params.AddIgnoredActor(Pawn);
		Params.AddIgnoredActor(Player);
		if (World->LineTraceSingleByChannel(Wall, Center, From, ECC_WorldStatic, Params))
		{
			From = Wall.Location - Dir * 90.f; // 벽 너머에는 세우지 않는다
		}
		From.Z = Mem.FloorZ;
		FVector To = Center + Dir * (bBehind ? FMath::Min(Mem.StopDist, Mem.BackDist) : Mem.StopDist);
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
		UE_LOG(LogUltBlackout, Log, TEXT("[UltBlackout] %d타 시작, 거리 %.0f%s"), Index + 1, FVector::Dist2D(From, Center), bBehind ? TEXT(" (바로 뒤)") : TEXT(""));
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
	Mem->BackDist = FMath::Max(Table(TEXT("ULT_BACK_DIST"), Mem->BackDist), 100.f);
	Mem->StopDist = Table(TEXT("ULT_STOP_DIST"), Mem->StopDist);
	Mem->HitRange = Table(TEXT("ULT_HIT_RANGE"), Mem->HitRange);
	Mem->HitDamage = Table(TEXT("ULT_HIT_DAMAGE"), Mem->HitDamage);
	Mem->ShakeScale = Table(TEXT("ULT_SHAKE_SCALE"), Mem->ShakeScale);
	Mem->FovDelta = Table(TEXT("ULT_FOV_DELTA"), Mem->FovDelta);
	Mem->ComboLight = Table(TEXT("ULT_COMBO_LIGHT"), Mem->ComboLight);
	Mem->GapSeconds = FMath::Max(Table(TEXT("ULT_GAP_SECONDS"), Mem->GapSeconds), 0.05f);
	Mem->FloorZ = Pawn->GetActorLocation().Z;
	Mem->LeapTilt = Table(TEXT("ULT_LEAP_TILT"), Mem->LeapTilt);
	Mem->LeapHeight = Table(TEXT("ULT_LEAP_HEIGHT"), Mem->LeapHeight);
	Mem->HitFxScale = Table(TEXT("ULT_HITFX_SCALE"), Mem->HitFxScale);
	Mem->ShockScale = Table(TEXT("ULT_SHOCK_SCALE"), Mem->ShockScale);
	Mem->DebrisScale = Table(TEXT("ULT_DEBRIS_SCALE"), Mem->DebrisScale);
	Mem->DashSeconds = FMath::Clamp(Table(TEXT("ULT_DASH_SECONDS"), Mem->DashSeconds), 0.08f, 0.55f);
	Mem->FinishMotion = FMath::RoundToInt(Table(TEXT("ULT_FINISH_MOTION"), 1.f));
	Mem->RockCount = FMath::Clamp(FMath::RoundToInt(Table(TEXT("ULT_ROCK_COUNT"), 14.f)), 0, 60);
	Mem->RockScale = Table(TEXT("ULT_ROCK_SCALE"), Mem->RockScale);
	Mem->HitStop = FMath::Clamp(Table(TEXT("ULT_HITSTOP"), Mem->HitStop), 0.f, 0.3f);
	Mem->SlamFx = FMath::RoundToInt(Table(TEXT("ULT_SLAM_FX"), 1.f));
	Mem->SlamScale = Table(TEXT("ULT_SLAM_SCALE"), Mem->SlamScale);
	Mem->SwingFx = FMath::RoundToInt(Table(TEXT("ULT_SWING_FX"), 1.f));
	Mem->SwingScale = Table(TEXT("ULT_SWING_SCALE"), Mem->SwingScale);
	Mem->SwingYaw = Table(TEXT("ULT_SWING_YAW"), Mem->SwingYaw);
	Mem->SwingRoll = Table(TEXT("ULT_SWING_ROLL"), Mem->SwingRoll);
	Mem->EntryFx = FMath::RoundToInt(Table(TEXT("ULT_ENTRY_FX"), 1.f));
	Mem->EntryScale = Table(TEXT("ULT_ENTRY_SCALE"), Mem->EntryScale);
	Mem->bUseTrail = FMath::RoundToInt(Table(TEXT("ULT_TRAIL"), 1.f));
	Mem->SoundVolume = Table(TEXT("ULT_SOUND_VOLUME"), Mem->SoundVolume);
	Mem->ThunderVolume = Table(TEXT("ULT_THUNDER_VOLUME"), Mem->ThunderVolume);
	Mem->DebrisSound = Table(TEXT("ULT_DEBRIS_SOUND"), Mem->DebrisSound);
	Mem->GrowlVolume = Table(TEXT("ULT_GROWL_VOLUME"), Mem->GrowlVolume);
	Mem->StunSeconds = FMath::Clamp(Table(TEXT("ULT_STUN_SECONDS"), Mem->StunSeconds), 0.f, 5.f);
	Mem->StunSway = Table(TEXT("ULT_STUN_SWAY"), Mem->StunSway);
	Mem->RainHeight = Table(TEXT("ULT_RAIN_HEIGHT"), Mem->RainHeight);
	Mem->SmokeScale = Table(TEXT("ULT_SMOKE_SCALE"), Mem->SmokeScale);
	Mem->DustRing = FMath::Clamp(FMath::RoundToInt(Table(TEXT("ULT_DUST_RING"), 7.f)), 0, 16);
	Mem->DustRadius = Table(TEXT("ULT_DUST_RADIUS"), Mem->DustRadius);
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

	// 암막난격 동안에만 비가 내린다. 비 효과가 없는 PC에서는 조용히 건너뛴다
	if (Table(TEXT("ULT_RAIN"), 1.f) >= 0.5f)
	{
		const APawn* RainTarget = UGameplayStatics::GetPlayerPawn(Pawn, 0);
		if (UNiagaraSystem* RainFx = LoadObject<UNiagaraSystem>(nullptr, TEXT("/Game/WeatherSystem/Rain/Particles/RainNiagaraSystem.RainNiagaraSystem")))
		{
			const FVector At = (RainTarget ? RainTarget->GetActorLocation() : Pawn->GetActorLocation()) + FVector(0.f, 0.f, Mem->RainHeight);
			Mem->Rain = UNiagaraFunctionLibrary::SpawnSystemAtLocation(Pawn->GetWorld(), RainFx, At, FRotator::ZeroRotator,
				FVector(FMath::Max(Table(TEXT("ULT_RAIN_SCALE"), 1.f), 0.1f)));
		}
		else
		{
			UE_LOG(LogUltBlackout, Warning, TEXT("[UltBlackout] 비 효과를 불러오지 못함"));
		}
		const float RainVolume = Table(TEXT("ULT_RAIN_VOLUME"), 0.6f);
		USoundBase* Storm = RainVolume > 0.f ? LoadObject<USoundBase>(nullptr, TEXT("/Game/Audio/AMB/AMB_StormRain.AMB_StormRain")) : nullptr;
		if (Storm)
		{
			Mem->RainSound = UGameplayStatics::CreateSound2D(Pawn, Storm, RainVolume);
			if (UAudioComponent* Comp = Mem->RainSound.Get()) // 갑자기 켜지지 않고 서서히 스며든다
			{
				Comp->FadeIn(Table(TEXT("ULT_SOUND_FADE"), 2.f), 1.f, 0.f, EAudioFaderCurve::SCurve);
			}
		}
	}

	const float MoodVolume = Table(TEXT("ULT_MOOD_VOLUME"), 0.5f);
	if (USoundBase* Mood = MoodVolume > 0.f ? LoadObject<USoundBase>(nullptr, TEXT("/Game/Audio/AMB/AMB_UltRain.AMB_UltRain"), nullptr, LOAD_NoWarn) : nullptr)
	{
		Mem->MoodSound = UGameplayStatics::CreateSound2D(Pawn, Mood, MoodVolume);
		if (UAudioComponent* Comp = Mem->MoodSound.Get())
		{
			Comp->FadeIn(Table(TEXT("ULT_SOUND_FADE"), 2.f), 1.f, 0.f, EAudioFaderCurve::SCurve);
		}
	}

	const float DroneVolume = Table(TEXT("ULT_DRONE_VOLUME"), 0.5f);
	if (USoundBase* Drone = DroneVolume > 0.f ? LoadObject<USoundBase>(nullptr, TEXT("/Game/Audio/AMB/AMB_DroneCreepy.AMB_DroneCreepy")) : nullptr)
	{
		if (USoundWave* Wave = Cast<USoundWave>(Drone)) // 5초짜리라 반복해서 스킬 끝까지 깐다
		{
			Wave->bLooping = true;
		}
		Mem->DroneSound = UGameplayStatics::CreateSound2D(Pawn, Drone, DroneVolume);
		if (UAudioComponent* Comp = Mem->DroneSound.Get())
		{
			Comp->FadeIn(FMath::Min(Table(TEXT("ULT_SOUND_FADE"), 2.f), 0.6f), 1.f, 0.f, EAudioFaderCurve::SCurve);
		}
	}

	RivenMusic::SetHold(true); // 암전되면 배경 음악을 빼고, 첫 달려들기에 다시 넣는다
	Pawn->Tags.AddUnique(TEXT("UltBlackout")); // 락온이 이 태그를 보고 스킬 동안 멈춘다
	CallBossEvent(Pawn, TEXT("UltHideStart"));

	const FString Msg = FString::Printf(TEXT("[UltBlackout] 암막 시작 (%.1f초 예정, 조명 %d개)"), HideSeconds, GSavedLights.Num());
	UE_LOG(LogUltBlackout, Log, TEXT("%s t=%.2f"), *Msg, Mem->StartTime);
	if (bShowDebugMessage && IsUltScreenDebugOn() && GEngine)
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

	if (UNiagaraComponent* Rain = Mem->Rain.Get()) // 비는 플레이어 머리 위를 따라다닌다
	{
		if (const APawn* Player = UGameplayStatics::GetPlayerPawn(Rain, 0))
		{
			Rain->SetWorldLocation(Player->GetActorLocation() + FVector(0.f, 0.f, Mem->RainHeight));
		}
	}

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
			if (Char && Char->GetMesh())
			{
				Mem->Mesh = Char->GetMesh();
				Mem->MeshBaseLoc = Char->GetMesh()->GetRelativeLocation();
				Mem->MeshBaseRot = Char->GetMesh()->GetRelativeRotation().Quaternion();
			}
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

		const FStrike S = GetStrike(*Mem, Mem->Strike);
		Mem->StrikeTime += DeltaSeconds;
		const float T = Mem->StrikeTime;
		const bool bLast = Mem->Strike >= GStrikeCount - 1;
		APawn* Player = UGameplayStatics::GetPlayerPawn(Pawn, 0);

		// 도끼 트레일: 휘두르는 구간에만
		if (!Mem->bTrailStarted && T >= S.HitAt - 0.25f)
		{
			Mem->bTrailStarted = true;
			StartWeaponTrails(*Mem, Pawn);
			URivenSoundSubsystem::Play(Pawn, Mem->Strike == 0 ? TEXT("AxeSwing") : TEXT("HeavySwing"), Mem->SoundVolume);
		}
		else if (Mem->bTrailStarted && !Mem->bTrailStopped && T >= S.HitAt + 0.3f)
		{
			Mem->bTrailStopped = true;
			StopWeaponTrails(*Mem, false);
		}

		// 돌진: 처음에는 느리고 끝에서 확 빨라진다
		if (T >= S.DashStart && T <= S.DashEnd + DeltaSeconds)
		{
			// 목표는 달려들기 시작하는 순간의 플레이어 위치. 그 뒤로는 따라가지 않는다
			if (!Mem->bDashShaken && Player)
			{
				const FVector Dir = (Mem->DashFrom - Player->GetActorLocation()).GetSafeNormal2D();
				Mem->DashTo = Player->GetActorLocation() + Dir * Mem->StopDist;
				Mem->DashTo.Z = Mem->FloorZ;
				Mem->PlayerAtStart = Player->GetActorLocation();
			}
			const float A = FMath::Clamp((T - S.DashStart) / (S.DashEnd - S.DashStart), 0.f, 1.f);
			Pawn->SetActorLocation(FMath::Lerp(Mem->DashFrom, Mem->DashTo, FMath::Pow(A, 1.7f)), false, nullptr, ETeleportType::TeleportPhysics);
			Pawn->SetActorRotation(FRotator(0.f, (Mem->DashTo - Mem->DashFrom).Rotation().Yaw, 0.f));
			if (!Mem->bDashShaken)
			{
				Mem->bDashShaken = true;
				URivenSoundSubsystem::Play(Pawn, TEXT("BossCharge"), Mem->SoundVolume); // 달려들기 시작
				if (Mem->Strike == 0) // 첫 달려들기: 음악이 크게 돌아오고 긴장음은 뒤로 물러난다
				{
					RivenMusic::SetBoost(FMath::Clamp(UTableValueLibrary::GetTuning(TEXT("ULT_MUSIC_BOOST"), 3.f), 0.f, 8.f));
					RivenMusic::SetHold(false);
					if (UAudioComponent* Drone = Mem->DroneSound.Get())
					{
						Drone->AdjustVolume(0.5f, 0.35f);
					}
				}
				if (Mem->Strike == 0 && Mem->GrowlVolume > 0.f) // 어둠에서 처음 튀어나올 때 으르렁
				{
					URivenSoundSubsystem::Play(Pawn, TEXT("BossGrowl"), Mem->SoundVolume * Mem->GrowlVolume);
				}
				PlayShake(Pawn, Mem->ShakeScale * 0.4f);
			}
		}

		// 도약하는 동안만 눕힌다: 0.1초에 눕고, 도착하면 0.18초에 일어선다
		SetLean(*Mem, S.Lean * FMath::Min(FMath::Clamp((T - S.DashStart) / 0.1f, 0.f, 1.f), 1.f - FMath::Clamp((T - S.DashEnd) / 0.18f, 0.f, 1.f)));

		if (!Mem->bHitDone && T >= S.HitAt)
		{
			Mem->bHitDone = true;
			PlayShake(Pawn, Mem->ShakeScale);
			const float Dist = Player ? FVector::Dist2D(Player->GetActorLocation(), Pawn->GetActorLocation()) : -1.f;
			const bool bHit = Player && Dist <= Mem->HitRange && DamagePlayer(Cast<ACharacter>(Player), Mem->HitDamage);
			UE_LOG(LogUltBlackout, Log, TEXT("[UltBlackout] %d타 %s (거리 %.0f)"), Mem->Strike + 1, bHit ? TEXT("맞음") : TEXT("빗나감"), Dist);
			if (bHit && bLast) // 기절은 마지막 타에만
			{
				StunPlayer(Cast<ACharacter>(Player), Mem->StunSeconds, Mem->StunSway);
			}
			if (bHit)
			{
				SpawnHitFx(World, Player->GetActorLocation(), Mem->HitFxScale);
			}
			SpawnSwingFx(Pawn, Mem->SwingFx, Mem->SwingScale, Mem->SwingYaw, Mem->SwingRoll);
			if (Mem->Strike == 0)
			{
				SpawnEntryFx(Pawn, Mem->EntryFx, Mem->EntryScale);
			}
			if (Mem->Strike >= 1) // 2타·3타는 내려찍기: 맞든 빗나가든 바닥이 터진다
			{
				URivenSoundSubsystem::Play(Pawn, TEXT("AxeSlam"), Mem->SoundVolume); // 내려찍기
				if (Mem->DebrisSound > 0.f) // 폭발음 위에 돌 파편 소리를 살짝 늦게 겹친다. 마지막 타가 가장 크다
				{
					URivenSoundSubsystem::Play(Pawn, TEXT("RockDebris"), Mem->SoundVolume * Mem->DebrisSound * (Mem->Strike == GStrikeCount - 1 ? 1.f : 0.7f), 0.08f);
				}
				SpawnSlamFx(Pawn, Mem->SlamFx, Mem->SlamScale);
				SpawnSmoke(Pawn, Mem->SmokeScale, Mem->DustRing, Mem->DustRadius);
				SpawnShockWave(Pawn, Mem->ShockScale);
				SpawnDebris(Pawn, Mem->DebrisScale);
				SpawnRocks(Pawn, bLast ? Mem->RockCount * 3 / 2 : Mem->RockCount, Mem->RockScale);
				HitStop(World, Mem->HitStop);
			}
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
		if (Mem->ThunderVolume > 0.f) // 번개가 치고 아주 살짝 뒤에 천둥
		{
			URivenSoundSubsystem::Play(Pawn, TEXT("Thunder"), Mem->SoundVolume * Mem->ThunderVolume, 0.08f);
		}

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

	if (const AAIController* Ai = OwnerComp.GetAIOwner())
	{
		if (APawn* Boss = Ai->GetPawn())
		{
			Boss->Tags.Remove(TEXT("UltBlackout"));
		}
	}
	RivenMusic::SetBoost(1.f);
	RivenMusic::SetHold(false); // 중간에 끊겨도 음악은 돌아온다
	StopWeaponTrails(*Mem, true);
	if (UNiagaraComponent* Rain = Mem->Rain.Get()) // 새 빗줄기만 멈추고, 떨어지던 것은 마저 떨어진 뒤 지운다
	{
		Rain->Deactivate();
		RemoveLater(Rain->GetWorld(), Rain, 2.f);
		Mem->Rain.Reset();
	}
	if (UAudioComponent* Drone = Mem->DroneSound.Get())
	{
		Drone->FadeOut(1.2f, 0.f);
		Mem->DroneSound.Reset();
	}
	if (UAudioComponent* Mood = Mem->MoodSound.Get())
	{
		Mood->FadeOut(1.5f, 0.f);
		Mem->MoodSound.Reset();
	}
	if (UAudioComponent* Storm = Mem->RainSound.Get())
	{
		Storm->FadeOut(1.5f, 0.f);
		Mem->RainSound.Reset();
	}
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
	SetLean(*Mem, 0.f);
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
		if (bShowDebugMessage && IsUltScreenDebugOn() && GEngine)
		{
			GEngine->AddOnScreenDebugMessage(-1, 6.f, FColor::Orange, Msg);
		}
	}
}

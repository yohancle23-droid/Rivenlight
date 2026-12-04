#include "SoftLockOnComponent.h"

#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/SkeletalMeshComponent.h"
#include "DrawDebugHelpers.h"
#include "Engine/Engine.h"
#include "EngineUtils.h"
#include "EnhancedInputComponent.h"
#include "GameFramework/Character.h"
#include "GameFramework/Controller.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "InputAction.h"

USoftLockOnComponent::USoftLockOnComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = false; // 돌 때·락온 중에만 켠다
}

// ===================== 연결 =====================

void USoftLockOnComponent::BeginPlay()
{
	Super::BeginPlay();

	AActor* Owner = GetOwner();
	if (!Owner)
	{
		return;
	}

	// 엔진 기본 데미지(Apply Damage)로 맞는 경우 대비. 지금 프로젝트는 BPI.TakeDamage라 이건 안 불린다
	Owner->OnTakeAnyDamage.AddUniqueDynamic(this, &USoftLockOnComponent::HandleTakeAnyDamage);

	// 맞은 순간: 플레이어 애니메이션에서 피격 몽타주가 시작되는 걸 신호로 쓴다
	if (ACharacter* Character = Cast<ACharacter>(Owner))
	{
		UAnimInstance* Anim = Character->GetMesh() ? Character->GetMesh()->GetAnimInstance() : nullptr;
		if (Anim)
		{
			Anim->OnMontageStarted.AddUniqueDynamic(this, &USoftLockOnComponent::HandleMontageStarted);
		}
		else if (bDrawDebug)
		{
			DebugPrint(TEXT("[락온] 경고: 애니메이션 인스턴스를 못 찾아 피격 연결 실패"), FColor::Red);
		}
	}

	// 입력: 입력 부품은 빙의 뒤에 생기므로, 지금 한 번 + 재시작(빙의) 때마다 연결 시도
	if (APawn* Pawn = Cast<APawn>(Owner))
	{
		Pawn->ReceiveRestartedDelegate.AddUniqueDynamic(this, &USoftLockOnComponent::HandlePawnRestarted);
	}
	TryBindInput();
}

void USoftLockOnComponent::HandlePawnRestarted(APawn* Pawn)
{
	TryBindInput();
}

void USoftLockOnComponent::TryBindInput()
{
	AActor* Owner = GetOwner();
	UInputComponent* Input = Owner ? Owner->InputComponent.Get() : nullptr;
	if (!Input || BoundInputComponent.Get() == Input)
	{
		return; // 아직 입력 부품이 없거나, 이미 이 입력 부품에 연결됨
	}

	UEnhancedInputComponent* Enhanced = Cast<UEnhancedInputComponent>(Input);
	if (Enhanced && AttackAction)
	{
		Enhanced->BindAction(AttackAction, ETriggerEvent::Started, this, &USoftLockOnComponent::HandleAttackStarted);
	}
	if (Enhanced && LockOnAction)
	{
		Enhanced->BindAction(LockOnAction, ETriggerEvent::Started, this, &USoftLockOnComponent::HandleLockOnPressed);
	}
	else if (LockOnKey.IsValid())
	{
		Input->BindKey(LockOnKey, IE_Pressed, this, &USoftLockOnComponent::HandleLockOnPressed);
	}
	BoundInputComponent = Input;
}

void USoftLockOnComponent::HandleAttackStarted()
{
	FaceTarget();
}

void USoftLockOnComponent::HandleLockOnPressed()
{
	ToggleLockOn();
}

bool USoftLockOnComponent::IsHitMontage(const UAnimMontage* Montage) const
{
	if (!Montage)
	{
		return false;
	}
	if (HitMontages.Num() > 0)
	{
		return HitMontages.Contains(Montage);
	}
	return Montage->GetName().Contains(TEXT("Hit"));
}

void USoftLockOnComponent::HandleMontageStarted(UAnimMontage* Montage)
{
	if (!bFaceAttackerOnDamage || !IsHitMontage(Montage))
	{
		return;
	}
	// 1대1 보스전: 락온 대상이 있으면 그쪽, 없으면 가장 가까운 적 = 때린 보스
	AActor* Target = LockedTarget.IsValid() ? LockedTarget.Get() : FindTarget();
	if (bEnabled)
	{
		StartTurn(Target, TEXT("피격"));
	}
}

void USoftLockOnComponent::HandleTakeAnyDamage(AActor* DamagedActor, float Damage, const UDamageType* DamageType, AController* InstigatedBy, AActor* DamageCauser)
{
	if (!bFaceAttackerOnDamage || !bEnabled)
	{
		return;
	}
	AActor* Attacker = (InstigatedBy && InstigatedBy->GetPawn()) ? InstigatedBy->GetPawn() : DamageCauser;
	StartTurn(Attacker, TEXT("데미지"));
}

// ===================== 대상 찾기 =====================

AActor* USoftLockOnComponent::FindTarget() const
{
	const AActor* Owner = GetOwner();
	UWorld* World = GetWorld();
	if (!Owner || !World)
	{
		return nullptr;
	}

	const FVector From = Owner->GetActorLocation();
	AActor* Best = nullptr;
	float BestDistSq = FMath::Square(LockOnRadiusCm);

	for (TActorIterator<APawn> It(World); It; ++It)
	{
		APawn* Pawn = *It;
		if (!IsValid(Pawn) || Pawn == Owner || Pawn->IsPlayerControlled())
		{
			continue;
		}
		if (!TargetTag.IsNone() && !Pawn->ActorHasTag(TargetTag))
		{
			continue;
		}
		const float DistSq = FVector::DistSquared2D(From, Pawn->GetActorLocation());
		if (DistSq <= BestDistSq)
		{
			BestDistSq = DistSq;
			Best = Pawn;
		}
	}
	return Best;
}

// ===================== 소프트 락온 (몸 보정) =====================

bool USoftLockOnComponent::FaceTarget()
{
	if (!bEnabled)
	{
		return false;
	}
	AActor* Target = LockedTarget.IsValid() ? LockedTarget.Get() : FindTarget();
	return StartTurn(Target, TEXT("공격"));
}

bool USoftLockOnComponent::FaceActor(AActor* Target)
{
	if (!bEnabled)
	{
		return false;
	}
	return StartTurn(Target, TEXT("호출"));
}

bool USoftLockOnComponent::StartTurn(AActor* Target, const TCHAR* Reason)
{
	AActor* Owner = GetOwner();
	if (!Owner || !Target || Target == Owner)
	{
		return false;
	}
	TurnTarget = Target;
	TurnReason = Reason;
	TurnElapsed = 0.f;
	bWatching = false;
	WatchElapsed = 0.f;
	bHasLastSetYaw = false;
	OverrideCount = 0;
	RefreshTickEnabled();

	if (bDrawDebug)
	{
		const FVector ToTarget = Target->GetActorLocation() - Owner->GetActorLocation();
		const float StartDiff = FMath::Abs(FMath::FindDeltaAngleDegrees(Owner->GetActorRotation().Yaw, ToTarget.Rotation().Yaw));
		DrawDebugLine(GetWorld(), Owner->GetActorLocation(), Target->GetActorLocation(), FColor::Cyan, false, 0.5f, 0, 2.f);
		DebugArrow(FColor::Yellow);
		DebugPrint(FString::Printf(TEXT("[락온] 시작(%s)  대상=%s  처음 차이=%.0f도"), *TurnReason, *Target->GetName(), StartDiff), FColor::Yellow);
	}
	return true;
}

void USoftLockOnComponent::StopTurn()
{
	TurnTarget.Reset();
	bWatching = false;
	RefreshTickEnabled();
}

void USoftLockOnComponent::TickTurn(float DeltaTime)
{
	AActor* Owner = GetOwner();
	AActor* Target = TurnTarget.Get();
	if (!Owner || !Target)
	{
		StopTurn();
		return;
	}

	TurnElapsed += DeltaTime;

	const FVector ToTarget = Target->GetActorLocation() - Owner->GetActorLocation();
	if (ToTarget.SizeSquared2D() < 1.f)
	{
		StopTurn();
		return;
	}

	const FRotator Current = Owner->GetActorRotation();
	const float DesiredYaw = ToTarget.Rotation().Yaw;
	const float RemainNow = FMath::Abs(FMath::FindDeltaAngleDegrees(Current.Yaw, DesiredYaw));

	// 확인용: 회전이 끝난 뒤 잠깐 지켜보고 최종 방향을 판정 (몸은 안 건드림)
	if (bWatching)
	{
		WatchElapsed += DeltaTime;
		if (WatchElapsed >= DebugWatchSeconds)
		{
			const bool bPass = RemainNow <= DebugPassAngleDeg;
			DebugArrow(bPass ? FColor::Green : FColor::Red);
			DebugPrint(FString::Printf(TEXT("[락온] (%s) %.1f초 뒤 남은 차이=%.0f도  -> %s"),
				*TurnReason, DebugWatchSeconds, RemainNow, bPass ? TEXT("보스를 봄 (통과)") : TEXT("보스를 안 봄 (실패)")),
				bPass ? FColor::Green : FColor::Red);
			StopTurn();
		}
		return;
	}

	// 확인용: 지난 프레임에 내가 넣은 방향이 지금 다르면, 다른 곳(BP/이동/애니)이 몸 방향을 바꾼 것
	if (bHasLastSetYaw && FMath::Abs(FMath::FindDeltaAngleDegrees(LastSetYaw, Current.Yaw)) > 0.5f)
	{
		++OverrideCount;
	}

	const float NewYaw = FMath::FixedTurn(Current.Yaw, DesiredYaw, TurnSpeedDegPerSec * DeltaTime);
	Owner->SetActorRotation(FRotator(Current.Pitch, NewYaw, Current.Roll));
	LastSetYaw = NewYaw;
	bHasLastSetYaw = true;

	const bool bDone = FMath::Abs(FMath::FindDeltaAngleDegrees(NewYaw, DesiredYaw)) < 1.f;
	if (bDone || TurnElapsed >= MaxTurnSeconds)
	{
		if (!bDrawDebug)
		{
			StopTurn();
			return;
		}
		DebugPrint(FString::Printf(TEXT("[락온] (%s) 회전 끝 %.2f초  남은 차이=%.0f도  덮어쓰기=%d회"),
			*TurnReason, TurnElapsed, FMath::Abs(FMath::FindDeltaAngleDegrees(NewYaw, DesiredYaw)), OverrideCount), FColor::White);
		bWatching = true;
		WatchElapsed = 0.f;
	}
}

// ===================== 카메라 락온 =====================

void USoftLockOnComponent::ToggleLockOn()
{
	if (LockedTarget.IsValid())
	{
		SetLockedTarget(nullptr, TEXT("키로 해제"));
		return;
	}
	AActor* Target = FindTarget();
	if (!Target)
	{
		if (bDrawDebug)
		{
			DebugPrint(TEXT("[락온] 카메라: 반경 안에 대상 없음"), FColor::Orange);
		}
		return;
	}
	SetLockedTarget(Target, TEXT("키로 켬"));
}

void USoftLockOnComponent::SetLookInputBlocked(bool bBlock)
{
	if (bBlock)
	{
		if (LookIgnoredController.IsValid() || !bIgnoreLookInputWhileLocked)
		{
			return;
		}
		const APawn* Pawn = Cast<APawn>(GetOwner());
		AController* Controller = Pawn ? Pawn->GetController() : nullptr;
		if (Controller)
		{
			Controller->SetIgnoreLookInput(true);
			LookIgnoredController = Controller;
		}
	}
	else if (AController* Controller = LookIgnoredController.Get())
	{
		Controller->SetIgnoreLookInput(false);
		LookIgnoredController.Reset();
	}
}

void USoftLockOnComponent::SetLockedTarget(AActor* NewTarget, const TCHAR* Reason)
{
	LockedTarget = NewTarget;
	SetLookInputBlocked(NewTarget != nullptr);
	RefreshTickEnabled();
	if (bDrawDebug)
	{
		DebugPrint(NewTarget
			? FString::Printf(TEXT("[락온] 카메라 고정 ON (%s)  대상=%s"), Reason, *NewTarget->GetName())
			: FString::Printf(TEXT("[락온] 카메라 고정 OFF (%s)"), Reason),
			NewTarget ? FColor::Cyan : FColor::Orange);
	}
}

void USoftLockOnComponent::TickLockOn(float DeltaTime)
{
	AActor* Owner = GetOwner();
	AActor* Target = LockedTarget.Get();
	APawn* Pawn = Cast<APawn>(Owner);
	AController* Controller = Pawn ? Pawn->GetController() : nullptr;
	if (!Owner || !IsValid(Target) || !Controller)
	{
		SetLockedTarget(nullptr, TEXT("대상 없음"));
		return;
	}
	if (FVector::Dist2D(Owner->GetActorLocation(), Target->GetActorLocation()) > BreakDistanceCm)
	{
		SetLockedTarget(nullptr, TEXT("멀어짐"));
		return;
	}

	// 카메라(컨트롤러 회전)를 대상 쪽으로 부드럽게 끌어간다. 카메라 붐이 컨트롤러 회전을 따라가므로 카메라가 돈다
	// 일반적인 방식: 플레이어 위치 -> 대상 (발 쪽) 바라보는 회전 = FindLookAtRotation, 그걸 컨트롤러 회전으로
	const FVector From = Owner->GetActorLocation();
	const FVector LookAt = Target->GetActorLocation() + FVector(0.f, 0.f, LookAtHeightCm);
	const FRotator Current = Controller->GetControlRotation();
	FRotator Desired = (LookAt - From).Rotation();
	Desired.Pitch = FMath::Clamp(FRotator::NormalizeAxis(Desired.Pitch), MinPitchDeg, MaxPitchDeg);
	Desired.Roll = 0.f;
	if (FVector::Dist2D(From, Target->GetActorLocation()) < MinYawUpdateDistanceCm)
	{
		Desired.Yaw = Current.Yaw; // 딱 붙었을 때는 좌우는 그대로
	}
	FRotator NewRot = FMath::RInterpTo(Current, Desired, DeltaTime, CameraInterpSpeed);
	NewRot.Roll = 0.f;
	Controller->SetControlRotation(NewRot);

	// 대상 머리 위 표시: 카메라를 향한 아래쪽 삼각형 (한 프레임씩 그림)
	FVector Right = FVector::RightVector;
	FVector Up = FVector::UpVector;
	if (APlayerController* PC = Cast<APlayerController>(Controller))
	{
		if (PC->PlayerCameraManager)
		{
			const FRotator CamRot = PC->PlayerCameraManager->GetCameraRotation();
			Right = FRotationMatrix(CamRot).GetUnitAxis(EAxis::Y);
			Up = FRotationMatrix(CamRot).GetUnitAxis(EAxis::Z);
		}
	}
	const FVector M = Target->GetActorLocation() + FVector(0.f, 0.f, MarkerHeightCm);
	const float S = 25.f;
	const FVector A = M + Up * S - Right * S;
	const FVector B = M + Up * S + Right * S;
	const FVector C = M - Up * S;
	UWorld* World = GetWorld();
	DrawDebugLine(World, A, B, FColor::Red, false, -1.f, SDPG_Foreground, 4.f);
	DrawDebugLine(World, B, C, FColor::Red, false, -1.f, SDPG_Foreground, 4.f);
	DrawDebugLine(World, C, A, FColor::Red, false, -1.f, SDPG_Foreground, 4.f);
}

// ===================== 공통 =====================

void USoftLockOnComponent::RefreshTickEnabled()
{
	SetComponentTickEnabled(TurnTarget.IsValid() || LockedTarget.IsValid());
}

void USoftLockOnComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);

	if (TurnTarget.IsValid())
	{
		TickTurn(DeltaTime);
	}
	if (LockedTarget.IsValid())
	{
		TickLockOn(DeltaTime);
	}
	RefreshTickEnabled();
}

void USoftLockOnComponent::DebugArrow(const FColor& Color) const
{
	const AActor* Owner = GetOwner();
	if (!Owner)
	{
		return;
	}
	const FVector From = Owner->GetActorLocation();
	DrawDebugDirectionalArrow(GetWorld(), From, From + Owner->GetActorForwardVector() * 150.f, 40.f, Color, false, 2.f, 0, 3.f);
}

void USoftLockOnComponent::DebugPrint(const FString& Msg, const FColor& Color) const
{
	UE_LOG(LogTemp, Log, TEXT("%s"), *Msg);
	if (GEngine)
	{
		GEngine->AddOnScreenDebugMessage(-1, 6.f, Color, Msg);
	}
}

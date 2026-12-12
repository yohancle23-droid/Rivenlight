#include "SoftLockOnComponent.h"

#include "AIController.h"
#include "Animation/AnimInstance.h"
#include "BehaviorTree/BehaviorTreeComponent.h"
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
#include "TableValueLibrary.h"

// 화면 디버그 글자 스위치. 콘솔에서 rl.ScreenDebug 1 로 켠다 (기본 꺼짐, 출력 로그에는 항상 남음)
static bool IsScreenDebugOn()
{
	const IConsoleVariable* V = IConsoleManager::Get().FindConsoleVariable(TEXT("rl.ScreenDebug"));
	return V && V->GetBool();
}


// 자주 바꾸는 락온 수치는 DT_System의 LOCKON_ 줄에서 읽는다 (몬스터 제작 스튜디오에서 수정). 줄이 없으면 부품의 값을 쓴다
static void LoadLockOnTuning(USoftLockOnComponent& C)
{
	auto Table = [](const TCHAR* Row, float Current) { return UTableValueLibrary::GetTuning(FName(Row), Current); };
	C.LockOnRadiusCm = Table(TEXT("LOCKON_RADIUS"), C.LockOnRadiusCm);
	C.TurnSpeedDegPerSec = Table(TEXT("LOCKON_TURN_SPEED"), C.TurnSpeedDegPerSec);
	C.CameraInterpSpeed = Table(TEXT("LOCKON_CAMERA_SPEED"), C.CameraInterpSpeed);
	C.LookAtHeightCm = Table(TEXT("LOCKON_LOOK_HEIGHT"), C.LookAtHeightCm);
	C.MinPitchDeg = Table(TEXT("LOCKON_MIN_PITCH"), C.MinPitchDeg);
	C.MaxPitchDeg = Table(TEXT("LOCKON_MAX_PITCH"), C.MaxPitchDeg);
	C.MarkerHeightCm = Table(TEXT("LOCKON_MARKER_HEIGHT"), C.MarkerHeightCm);
	C.MarkerRadiusAt10m = Table(TEXT("LOCKON_MARKER_RADIUS"), C.MarkerRadiusAt10m);
}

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
	RefreshTickEnabled(); // 순간이동 감시가 켜져 있으면 처음부터 틱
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
	return FindNearestWithin(LockOnRadiusCm);
}

AActor* USoftLockOnComponent::FindNearestWithin(float RadiusCm) const
{
	const AActor* Owner = GetOwner();
	UWorld* World = GetWorld();
	if (!Owner || !World)
	{
		return nullptr;
	}

	const FVector From = Owner->GetActorLocation();
	AActor* Best = nullptr;
	float BestDistSq = RadiusCm > 0.f ? FMath::Square(RadiusCm) : TNumericLimits<float>::Max();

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
	LoadLockOnTuning(*this);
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
	LoadLockOnTuning(*this); // 락온을 켤 때마다 다시 읽는다 (플레이 중에 고쳐도 바로 반영)
	AActor* Target = FindNearestWithin(CameraLockOnRadiusCm);
	if (!Target)
	{
		if (bDrawDebug)
		{
			DebugPrint(TEXT("[락온] 카메라: 대상 없음"), FColor::Orange);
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
	// 암막난격 중(보스에 UltBlackout 태그)에는 보스가 멀리 순간이동하므로 거리로는 풀지 않고, 조준점을 작게 그린다
	const bool bUlt = Target->ActorHasTag(TEXT("UltBlackout"));

	if (!bUlt && BreakDistanceCm > 0.f && FVector::Dist2D(Owner->GetActorLocation(), Target->GetActorLocation()) > BreakDistanceCm)
	{
		SetLockedTarget(nullptr, TEXT("멀어짐"));
		return;
	}

	// 대상이 숨어 있으면(암막난격) 카메라도 따라가지 않고 조준점도 그리지 않는다: 위치를 알려 주게 된다
	if (Target->IsHidden() && !bUlt) // 암막난격은 숨어 있는 동안에도 락온을 유지한다
	{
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

	// 조준점 (명조식): 대상 몸통 가운데에 금색 원 + 안쪽 흰 마름모. 카메라를 향하게, 한 프레임씩 그림
	APlayerController* PC = Cast<APlayerController>(Controller);
	if (!PC || !PC->PlayerCameraManager)
	{
		return;
	}
	const FVector CamLoc = PC->PlayerCameraManager->GetCameraLocation();
	const FRotator CamRot = PC->PlayerCameraManager->GetCameraRotation();
	const FVector Right = FRotationMatrix(CamRot).GetUnitAxis(EAxis::Y);
	const FVector Up = FRotationMatrix(CamRot).GetUnitAxis(EAxis::Z);

	const FVector M = Target->GetActorLocation() + FVector(0.f, 0.f, MarkerHeightCm);
	// 거리에 비례해 키워서 화면에서는 늘 같은 크기로 보이게
	const float Scale = FMath::Max(FVector::Dist(CamLoc, M), 100.f) / 1000.f;
	const float Shrink = bUlt ? FMath::Clamp(UTableValueLibrary::GetTuning(FName(TEXT("LOCKON_ULT_SCALE")), 0.45f), 0.1f, 1.f) : 1.f;
	const float R = MarkerRadiusAt10m * Scale * Shrink;

	UWorld* World = GetWorld();
	DrawDebugCircle(World, M, R, 40, MarkerColor, false, -1.f, SDPG_Foreground, 1.5f * Scale * Shrink, Right, Up, false);

	// 안쪽 흰 점: 화면 픽셀 크기로 고정되어 거리와 상관없이 같은 크기, 항상 맨 앞에 그려짐
	// (처음엔 얇은 상자 마름모로 그렸는데 3픽셀 정도로 작고 보스 몸에 가려져 안 보였음)
	DrawDebugPoint(World, M, 7.f * FMath::Max(Shrink, 0.4f), FColor::White, false, -1.f, SDPG_Foreground);
}

// ===================== 공통 =====================

void USoftLockOnComponent::RefreshTickEnabled()
{
	SetComponentTickEnabled(TurnTarget.IsValid() || LockedTarget.IsValid() || ShouldWatchJumps());
}

void USoftLockOnComponent::TickJumpWatch(float DeltaTime)
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	for (TActorIterator<APawn> It(World); It; ++It)
	{
		APawn* Pawn = *It;
		if (!IsValid(Pawn) || Pawn == GetOwner() || Pawn->IsPlayerControlled())
		{
			continue;
		}
		const FVector Now = Pawn->GetActorLocation();
		if (const FVector* Prev = LastEnemyLocations.Find(Pawn))
		{
			const float Moved = FVector::Dist(*Prev, Now);
			if (Moved > JumpWatchThresholdCm)
			{
				// 그 순간 재생 중인 몽타주와 위치(초)
				FString MontageInfo = TEXT("없음");
				if (const ACharacter* Character = Cast<ACharacter>(Pawn))
				{
					if (UAnimMontage* Montage = Character->GetCurrentMontage())
					{
						const UAnimInstance* Anim = Character->GetMesh() ? Character->GetMesh()->GetAnimInstance() : nullptr;
						MontageInfo = FString::Printf(TEXT("%s(%.2f초)"), *Montage->GetName(), Anim ? Anim->Montage_GetPosition(Montage) : -1.f);
					}
				}
				// 그 순간 실행 중인 BT 태스크
				FString TaskInfo = TEXT("모름");
				if (const AAIController* AIC = Cast<AAIController>(Pawn->GetController()))
				{
					if (const UBehaviorTreeComponent* BT = Cast<UBehaviorTreeComponent>(AIC->GetBrainComponent()))
					{
						TaskInfo = BT->DescribeActiveTasks();
					}
				}
				const float ToPlayer = GetOwner() ? FVector::Dist2D(Now, GetOwner()->GetActorLocation()) : -1.f;
				DebugPrint(FString::Printf(TEXT("[순간이동 감시] %s 한 프레임에 %.0fcm 이동  프레임시간=%.3f초  몽타주=%s  BT=%s  이동 후 플레이어까지 %.0fcm"),
					*Pawn->GetName(), Moved, DeltaTime, *MontageInfo, *TaskInfo, ToPlayer), FColor::Magenta);
			}
		}
		LastEnemyLocations.Add(Pawn, Now);
	}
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
	if (ShouldWatchJumps())
	{
		TickJumpWatch(DeltaTime);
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
	if (IsScreenDebugOn() && GEngine)
	{
		GEngine->AddOnScreenDebugMessage(-1, 6.f, Color, Msg);
	}
}

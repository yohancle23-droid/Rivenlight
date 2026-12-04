#include "SoftLockOnComponent.h"

#include "DrawDebugHelpers.h"
#include "Engine/Engine.h"
#include "EngineUtils.h"
#include "EnhancedInputComponent.h"
#include "GameFramework/Controller.h"
#include "GameFramework/Pawn.h"
#include "InputAction.h"

USoftLockOnComponent::USoftLockOnComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = false; // 돌 때만 켠다
}

void USoftLockOnComponent::BeginPlay()
{
	Super::BeginPlay();

	AActor* Owner = GetOwner();
	if (!Owner)
	{
		return;
	}

	// 맞은 순간: 캐릭터의 "데미지 받음" 이벤트에 직접 연결
	Owner->OnTakeAnyDamage.AddUniqueDynamic(this, &USoftLockOnComponent::HandleTakeAnyDamage);

	// 공격 입력: 입력 부품은 빙의 뒤에 생기므로, 지금 한 번 + 재시작(빙의) 때마다 연결 시도
	if (APawn* Pawn = Cast<APawn>(Owner))
	{
		Pawn->ReceiveRestartedDelegate.AddUniqueDynamic(this, &USoftLockOnComponent::HandlePawnRestarted);
	}
	TryBindAttackInput();
}

void USoftLockOnComponent::HandlePawnRestarted(APawn* Pawn)
{
	TryBindAttackInput();
}

void USoftLockOnComponent::TryBindAttackInput()
{
	if (!AttackAction)
	{
		return;
	}
	AActor* Owner = GetOwner();
	UEnhancedInputComponent* Input = Owner ? Cast<UEnhancedInputComponent>(Owner->InputComponent) : nullptr;
	if (!Input || BoundInputComponent.Get() == Input)
	{
		return; // 아직 입력 부품이 없거나, 이미 이 입력 부품에 연결됨
	}
	Input->BindAction(AttackAction, ETriggerEvent::Started, this, &USoftLockOnComponent::HandleAttackStarted);
	BoundInputComponent = Input;
}

void USoftLockOnComponent::HandleAttackStarted()
{
	FaceTarget();
}

void USoftLockOnComponent::HandleTakeAnyDamage(AActor* DamagedActor, float Damage, const UDamageType* DamageType, AController* InstigatedBy, AActor* DamageCauser)
{
	if (!bFaceAttackerOnDamage)
	{
		return;
	}
	// 때린 몸(보스 폰)을 먼저, 없으면 데미지를 낸 액터(무기 등)
	AActor* Attacker = (InstigatedBy && InstigatedBy->GetPawn()) ? InstigatedBy->GetPawn() : DamageCauser;
	FaceActor(Attacker);
}

AActor* USoftLockOnComponent::FindTarget() const
{
	const AActor* Owner = GetOwner();
	UWorld* World = GetWorld();
	if (!Owner || !World)
	{
		return nullptr;
	}

	const FVector From = Owner->GetActorLocation();
	const float RadiusSq = FMath::Square(LockOnRadiusCm);
	AActor* Best = nullptr;
	float BestDistSq = RadiusSq;

	for (TActorIterator<APawn> It(World); It; ++It)
	{
		APawn* Pawn = *It;
		if (!Pawn || Pawn == Owner || Pawn->IsPlayerControlled() || !IsValid(Pawn))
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

bool USoftLockOnComponent::FaceTarget()
{
	if (!bEnabled)
	{
		return false;
	}
	return StartTurn(FindTarget());
}

bool USoftLockOnComponent::FaceActor(AActor* Target)
{
	if (!bEnabled)
	{
		return false;
	}
	return StartTurn(Target);
}

bool USoftLockOnComponent::StartTurn(AActor* Target)
{
	if (!Target || Target == GetOwner())
	{
		return false;
	}
	TurnTarget = Target;
	TurnElapsed = 0.f;
	bWatching = false;
	WatchElapsed = 0.f;
	bHasLastSetYaw = false;
	OverrideCount = 0;
	SetComponentTickEnabled(true);

	if (bDrawDebug && GetOwner())
	{
		const FVector ToTarget = Target->GetActorLocation() - GetOwner()->GetActorLocation();
		const float StartDiff = FMath::Abs(FMath::FindDeltaAngleDegrees(GetOwner()->GetActorRotation().Yaw, ToTarget.Rotation().Yaw));
		DrawDebugLine(GetWorld(), GetOwner()->GetActorLocation(), Target->GetActorLocation(), FColor::Cyan, false, 0.5f, 0, 2.f);
		DebugArrow(FColor::Yellow);
		DebugPrint(FString::Printf(TEXT("[락온] 시작  대상=%s  처음 차이=%.0f도"), *Target->GetName(), StartDiff), FColor::Yellow);
	}
	return true;
}

void USoftLockOnComponent::StopTurn()
{
	TurnTarget.Reset();
	bWatching = false;
	SetComponentTickEnabled(false);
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

void USoftLockOnComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);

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
			DebugPrint(FString::Printf(TEXT("[락온] %.1f초 뒤 남은 차이=%.0f도  -> %s"),
				DebugWatchSeconds, RemainNow, bPass ? TEXT("보스를 봄 (통과)") : TEXT("보스를 안 봄 (실패)")),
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
		DebugPrint(FString::Printf(TEXT("[락온] 회전 끝 %.2f초  남은 차이=%.0f도  덮어쓰기=%d회"),
			TurnElapsed, FMath::Abs(FMath::FindDeltaAngleDegrees(NewYaw, DesiredYaw)), OverrideCount), FColor::White);
		bWatching = true;
		WatchElapsed = 0.f;
	}
}

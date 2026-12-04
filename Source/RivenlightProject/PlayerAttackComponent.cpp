#include "PlayerAttackComponent.h"

#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/Engine.h"
#include "EnhancedInputComponent.h"
#include "GameFramework/Character.h"
#include "InputAction.h"
#include "SoftLockOnComponent.h"
#include "TableValueLibrary.h"
#include "TimerManager.h"

UPlayerAttackComponent::UPlayerAttackComponent()
{
	PrimaryComponentTick.bCanEverTick = false;
}

void UPlayerAttackComponent::BeginPlay()
{
	Super::BeginPlay();

	if (APawn* Pawn = Cast<APawn>(GetOwner()))
	{
		Pawn->ReceiveRestartedDelegate.AddUniqueDynamic(this, &UPlayerAttackComponent::HandlePawnRestarted);
	}
	TryBindInput();
}

void UPlayerAttackComponent::HandlePawnRestarted(APawn* Pawn)
{
	TryBindInput();
}

void UPlayerAttackComponent::TryBindInput()
{
	AActor* Owner = GetOwner();
	UInputComponent* Input = Owner ? Owner->InputComponent.Get() : nullptr;
	if (!Input || BoundInputComponent.Get() == Input)
	{
		return;
	}

	UEnhancedInputComponent* Enhanced = Cast<UEnhancedInputComponent>(Input);
	if (Enhanced && LightAttackAction)
	{
		Enhanced->BindAction(LightAttackAction, ETriggerEvent::Started, this, &UPlayerAttackComponent::StartLightAttackFromInput);
	}
	if (Enhanced && HeavyAttackAction)
	{
		Enhanced->BindAction(HeavyAttackAction, ETriggerEvent::Started, this, &UPlayerAttackComponent::StartHeavyAttackFromInput);
	}
	else if (HeavyAttackKey.IsValid())
	{
		Input->BindKey(HeavyAttackKey, IE_Pressed, this, &UPlayerAttackComponent::StartHeavyAttackFromInput);
	}
	BoundInputComponent = Input;
}

void UPlayerAttackComponent::StartLightAttackFromInput()
{
	StartLightAttack();
}

void UPlayerAttackComponent::StartHeavyAttackFromInput()
{
	StartHeavyAttack();
}

bool UPlayerAttackComponent::StartLightAttack()
{
	return StartAttack(false);
}

bool UPlayerAttackComponent::StartHeavyAttack()
{
	return StartAttack(true);
}

bool UPlayerAttackComponent::IsAttacking() const
{
	const ACharacter* Character = Cast<ACharacter>(GetOwner());
	const UAnimInstance* Anim = (Character && Character->GetMesh()) ? Character->GetMesh()->GetAnimInstance() : nullptr;
	UAnimMontage* Montage = PlayingMontage.Get();
	return Anim && Montage && Anim->Montage_IsPlaying(Montage);
}

bool UPlayerAttackComponent::StartAttack(bool bHeavy)
{
	ACharacter* Character = Cast<ACharacter>(GetOwner());
	if (!Character)
	{
		return false;
	}

	// 공격 중에 다시 누른 건 무시한다 (누를 때마다 처음부터 다시 틀어서 산만해지는 것 방지)
	if (IsAttacking())
	{
		return false;
	}

	UAnimMontage* Montage = bHeavy ? HeavyMontage.Get() : (LightMontage ? LightMontage.Get() : HeavyMontage.Get());
	if (!Montage)
	{
		DebugPrint(TEXT("[공격] 경고: 몽타주가 비어 있음"), FColor::Red);
		return false;
	}

	const float Power = bHeavy
		? UTableValueLibrary::GetTuning(TEXT("PLAYER_HEAVY_POWER"), DefaultHeavyPower)
		: UTableValueLibrary::GetTuning(TEXT("PLAYER_LIGHT_POWER"), DefaultLightPower);

	// 재생 속도도 표에서 읽는다 (1.0 = 원래 속도). 히트박스 노티파이도 같은 비율로 당겨지거나 밀린다
	float PlayRate = bHeavy
		? UTableValueLibrary::GetTuning(TEXT("PLAYER_HEAVY_PLAY_RATE"), 1.f)
		: UTableValueLibrary::GetTuning(TEXT("PLAYER_LIGHT_PLAY_RATE"), 1.f);
	if (PlayRate <= 0.f)
	{
		PlayRate = 1.f;
	}

	const float Length = Character->PlayAnimMontage(Montage, PlayRate);
	if (Length <= 0.f)
	{
		return false;
	}

	CurrentPower = Power;
	bCurrentIsHeavy = bHeavy;
	PlayingMontage = Montage;

	UWorld* World = GetWorld();
	World->GetTimerManager().ClearTimer(LightEndTimer);

	// 몸을 보스 쪽으로 돌린다. 약공격은 락온 부품이 IA_Attack을 직접 듣고 있으므로 강공격만 여기서 부른다
	if (bHeavy)
	{
		if (USoftLockOnComponent* LockOn = Character->FindComponentByClass<USoftLockOnComponent>())
		{
			LockOn->FaceTarget();
		}
	}

	if (!bHeavy && !LightMontage)
	{
		const float EndSeconds = UTableValueLibrary::GetTuning(TEXT("PLAYER_LIGHT_END_TIME"), DefaultLightEndSeconds);
		const float RealEnd = EndSeconds / PlayRate; // 애니메이션 시간 -> 실제 시간
		if (RealEnd > 0.f && RealEnd < Length)
		{
			World->GetTimerManager().SetTimer(LightEndTimer, this, &UPlayerAttackComponent::HandleLightEnd, RealEnd, false);
		}
		DebugPrint(FString::Printf(TEXT("[공격] 약공격  %s  위력 x%.2f  속도 x%.2f  %.2f초에서 끊음"), *Montage->GetName(), Power, PlayRate, RealEnd), FColor::Cyan);
	}
	else
	{
		DebugPrint(FString::Printf(TEXT("[공격] %s  %s  위력 x%.2f  속도 x%.2f  길이 %.2f초"), bHeavy ? TEXT("강공격") : TEXT("약공격"), *Montage->GetName(), Power, PlayRate, Length),
			bHeavy ? FColor::Orange : FColor::Cyan);
	}
	return true;
}

float UPlayerAttackComponent::GetAttackDamage() const
{
	const float Base = UTableValueLibrary::GetCharacter(CharacterRowId, TEXT("AttackDamageToBoss"), DefaultBaseDamage);
	// 표 칸이 0으로 비어 있으면 기본값을 쓴다
	const float UsedBase = Base > 0.f ? Base : DefaultBaseDamage;
	const float Damage = UsedBase * CurrentPower;
	DebugPrint(FString::Printf(TEXT("[공격] 명중  %s  기본 %.0f x 위력 %.2f = 데미지 %.0f"),
		bCurrentIsHeavy ? TEXT("강공격") : TEXT("약공격"), UsedBase, CurrentPower, Damage), FColor::White);
	return Damage;
}

void UPlayerAttackComponent::HandleLightEnd()
{
	ACharacter* Character = Cast<ACharacter>(GetOwner());
	UAnimInstance* Anim = (Character && Character->GetMesh()) ? Character->GetMesh()->GetAnimInstance() : nullptr;
	UAnimMontage* Montage = PlayingMontage.Get();
	// 피격 등으로 이미 다른 몽타주로 바뀌었으면 건드리지 않는다
	if (Anim && Montage && !bCurrentIsHeavy && Anim->Montage_IsPlaying(Montage))
	{
		Anim->Montage_Stop(LightBlendOutSeconds, Montage);
	}
}

void UPlayerAttackComponent::DebugPrint(const FString& Msg, const FColor& Color) const
{
	UE_LOG(LogTemp, Log, TEXT("%s"), *Msg);
	if (bDrawDebug && GEngine)
	{
		GEngine->AddOnScreenDebugMessage(-1, 4.f, Color, Msg);
	}
}

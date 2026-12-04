#include "PlayerAttackComponent.h"

#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"
#include "Components/PrimitiveComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "DamageFloaterSubsystem.h"
#include "Engine/Engine.h"
#include "UObject/UnrealType.h"
#include "EnhancedInputComponent.h"
#include "GameFramework/Character.h"
#include "InputAction.h"
#include "SoftLockOnComponent.h"
#include "TableValueLibrary.h"
#include "TimerManager.h"

UPlayerAttackComponent::UPlayerAttackComponent()
{
	// 공격 중에만 켜서 히트박스가 켜지는 순간을 본다
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = false;
}

UPrimitiveComponent* UPlayerAttackComponent::FindHitbox()
{
	if (!HitboxComp.IsValid() && GetOwner())
	{
		TArray<UPrimitiveComponent*> Prims;
		GetOwner()->GetComponents<UPrimitiveComponent>(Prims);
		for (UPrimitiveComponent* P : Prims)
		{
			if (P && P->GetFName() == HitboxComponentName)
			{
				HitboxComp = P;
				break;
			}
		}
	}
	return HitboxComp.Get();
}

bool UPlayerAttackComponent::IsHitboxOn()
{
	const UPrimitiveComponent* Box = FindHitbox();
	return Box && Box->IsCollisionEnabled() && Box->GetGenerateOverlapEvents();
}

void UPlayerAttackComponent::StartNewWindow(const TCHAR* Reason)
{
	if (IgnoredCount > 0)
	{
		DebugPrint(FString::Printf(TEXT("[판정] 구간 %d 끝: 같은 대상 중복 %d번 막음"), WindowIndex, IgnoredCount), FColor::Silver);
	}
	HitThisWindow.Reset();
	IgnoredCount = 0;
	++WindowIndex;
	UE_LOG(LogTemp, Log, TEXT("[판정] 구간 %d 시작 (%s)"), WindowIndex, Reason);
}

void UPlayerAttackComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);

	const bool bOn = IsHitboxOn();
	if (bOn && !bHitboxWasOn)
	{
		StartNewWindow(TEXT("히트박스 켜짐"));
	}
	bHitboxWasOn = bOn;

	if (!IsAttacking())
	{
		StartNewWindow(TEXT("공격 끝"));
		SetComponentTickEnabled(false);
	}
}

bool UPlayerAttackComponent::TryRegisterHit(AActor* OtherActor, UPrimitiveComponent* OtherComp)
{
	if (!OtherActor || OtherActor == GetOwner())
	{
		return false;
	}

	// 히트박스가 방금 켜졌는데 Tick이 아직 못 봤으면 여기서 새 구간으로 처리한다 (같은 프레임에 겹침이 먼저 올 수 있음)
	const bool bOn = IsHitboxOn();
	if (bOn && !bHitboxWasOn)
	{
		StartNewWindow(TEXT("히트박스 켜짐"));
		bHitboxWasOn = true;
	}

	const double Now = GetWorld()->GetTimeSeconds();
	const FString CompName = OtherComp ? OtherComp->GetName() : TEXT("?");
	if (const double* Last = HitThisWindow.Find(OtherActor))
	{
		// 보조 규칙: 히트박스 켜짐을 못 읽는 경우에도 한참 뒤의 타격(강공격 2타째)은 새 타격으로 본다
		if (Now - *Last < SameTargetRehitSeconds)
		{
			++IgnoredCount;
			UE_LOG(LogTemp, Log, TEXT("[판정] 무시  %s / %s  (구간 %d에서 이미 맞힘, %.2f초 전)"),
				*OtherActor->GetName(), *CompName, WindowIndex, Now - *Last);
			return false;
		}
	}

	HitThisWindow.Add(OtherActor, Now);
	DebugPrint(FString::Printf(TEXT("[판정] 맞힘  %s / %s  (구간 %d)"), *OtherActor->GetName(), *CompName, WindowIndex), FColor::Green);

	// ---- 치명타 굴리기 (T-27) ----
	CheckArmorBreak(OtherActor);
	const bool bExposed = IsExposed(OtherActor);
	const float ChancePct = bExposed
		? UTableValueLibrary::GetTuning(TEXT("BREAK_CRIT_CHANCE"), 30.f)
		: UTableValueLibrary::GetTuning(TEXT("PLAYER_CRIT_CHANCE"), 0.f);
	const float CritMult = UTableValueLibrary::GetTuning(TEXT("PLAYER_CRIT_MULT"), 2.f);
	const float Roll = FMath::FRandRange(0.f, 100.f);
	bLastHitCritical = ChancePct > 0.f && Roll < ChancePct;

	const float Base = GetBaseDamage();
	const float NoCrit = Base * CurrentPower;
	PendingDamage = bLastHitCritical ? NoCrit * CritMult : NoCrit;

	DebugPrint(FString::Printf(TEXT("[공격] 명중  %s  기본 %.0f x 위력 %.2f = 데미지 %.0f"),
		bCurrentIsHeavy ? TEXT("강공격") : TEXT("약공격"), Base, CurrentPower, NoCrit), FColor::White);
	if (ChancePct > 0.f)
	{
		DebugPrint(bLastHitCritical
			? FString::Printf(TEXT("[치명타] 터짐  굴림 %.1f < 확률 %.0f%%  ->  %.0f x %.2f = %.0f"), Roll, ChancePct, NoCrit, CritMult, PendingDamage)
			: FString::Printf(TEXT("[치명타] 안 터짐  굴림 %.1f >= 확률 %.0f%%"), Roll, ChancePct),
			bLastHitCritical ? FColor::Orange : FColor::Silver);
	}

	// 데미지 숫자: 보스가 받는 피해 배수(DefenseMult)까지 곱한, 실제로 깎이는 값을 보여 준다
	if (bShowDamageNumbers)
	{
		if (UDamageFloaterSubsystem* Floater = GetWorld()->GetSubsystem<UDamageFloaterSubsystem>())
		{
			Floater->ShowDamage(GetFloaterLocation(OtherActor), PendingDamage * ReadDamageTakenMult(OtherActor), bLastHitCritical);
		}
	}

	// 이 타격으로 갑옷이 깨졌는지는 보스가 데미지를 받은 뒤에야 알 수 있으므로 다음 프레임에 확인한다
	TWeakObjectPtr<AActor> WeakTarget = OtherActor;
	GetWorld()->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateWeakLambda(this, [this, WeakTarget]()
	{
		if (AActor* T = WeakTarget.Get())
		{
			CheckArmorBreak(T);
		}
	}));
	return true;
}

float UPlayerAttackComponent::GetBaseDamage() const
{
	const float Base = UTableValueLibrary::GetCharacter(CharacterRowId, TEXT("AttackDamageToBoss"), DefaultBaseDamage);
	// 표 칸이 0으로 비어 있으면 기본값을 쓴다
	return Base > 0.f ? Base : DefaultBaseDamage;
}

void UPlayerAttackComponent::CheckArmorBreak(AActor* Target)
{
	if (!Target)
	{
		return;
	}
	const FBoolProperty* Prop = FindFProperty<FBoolProperty>(Target->GetClass(), ArmorBrokenVariableName);
	if (!Prop)
	{
		if (!bWarnedMissingArmorVar)
		{
			bWarnedMissingArmorVar = true;
			UE_LOG(LogTemp, Warning, TEXT("[치명타] %s 에 bool 변수 %s 가 없음 -> 노출 판정 못 함 (평소 확률만 씀)"), *Target->GetName(), *ArmorBrokenVariableName.ToString());
		}
		return;
	}
	const bool bBroken = Prop->GetPropertyValue_InContainer(Target);
	bool& bWasBroken = LastArmorBroken.FindOrAdd(Target);
	if (bBroken && !bWasBroken)
	{
		const float Seconds = UTableValueLibrary::GetTuning(TEXT("BREAK_EXPOSURE_SECONDS"), 20.f);
		ExposureEndSeconds.Add(Target, GetWorld()->GetTimeSeconds() + Seconds);
		DebugPrint(FString::Printf(TEXT("[치명타] 갑옷 파괴 감지 -> %.0f초 동안 치명타 확률 %.0f%%"),
			Seconds, UTableValueLibrary::GetTuning(TEXT("BREAK_CRIT_CHANCE"), 30.f)), FColor::Orange);
	}
	bWasBroken = bBroken;
}

bool UPlayerAttackComponent::IsExposed(AActor* Target) const
{
	const double* End = ExposureEndSeconds.Find(Target);
	return End && GetWorld()->GetTimeSeconds() < *End;
}

float UPlayerAttackComponent::ReadDamageTakenMult(AActor* Target) const
{
	const FProperty* Prop = Target ? FindFProperty<FProperty>(Target->GetClass(), DamageTakenMultVariableName) : nullptr;
	if (const FDoubleProperty* D = CastField<FDoubleProperty>(Prop))
	{
		return static_cast<float>(D->GetPropertyValue_InContainer(Target));
	}
	if (const FFloatProperty* F = CastField<FFloatProperty>(Prop))
	{
		return F->GetPropertyValue_InContainer(Target);
	}
	return 1.f;
}

FVector UPlayerAttackComponent::GetFloaterLocation(AActor* Target) const
{
	// 보스 몸통 윗부분 (전체 높이의 약 70% 지점)
	FVector Origin, Extent;
	Target->GetActorBounds(true, Origin, Extent);
	return Origin + FVector(0.0, 0.0, Extent.Z * 0.4);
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
	PendingDamage = -1.f;

	// 새 공격 = 새 판정 구간. 히트박스가 켜지는 순간을 보려고 Tick을 켠다
	StartNewWindow(bHeavy ? TEXT("강공격 시작") : TEXT("약공격 시작"));
	bHitboxWasOn = IsHitboxOn();
	SetComponentTickEnabled(true);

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
	// Try Register Hit에서 정한 값 (치명타 포함). 그 노드를 안 거친 옛 연결이면 기본 x 위력
	return PendingDamage >= 0.f ? PendingDamage : GetBaseDamage() * CurrentPower;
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

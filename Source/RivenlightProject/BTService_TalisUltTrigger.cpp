#include "BTService_TalisUltTrigger.h"

#include "AIController.h"
#include "BehaviorTree/BehaviorTreeComponent.h"
#include "BehaviorTree/BlackboardComponent.h"
#include "Engine/Engine.h"
#include "GameFramework/Pawn.h"
#include "UObject/UnrealType.h"
#include "HAL/IConsoleManager.h"

// 화면 글씨는 콘솔의 rl.ScreenDebug 1 일 때만 보인다 (기본 꺼짐, 출력 로그에는 남음)
static bool IsUltHudDebugOn()
{
	const IConsoleVariable* V = IConsoleManager::Get().FindConsoleVariable(TEXT("rl.ScreenDebug"));
	return V && V->GetBool();
}

DEFINE_LOG_CATEGORY_STATIC(LogUltTrigger, Log, All);

UBTService_TalisUltTrigger::UBTService_TalisUltTrigger()
{
	NodeName = TEXT("Talis Ult Trigger");
	Interval = 0.2f;
	RandomDeviation = 0.f;
	bNotifyBecomeRelevant = false;
	bNotifyCeaseRelevant = false;
}

FString UBTService_TalisUltTrigger::GetStaticDescription() const
{
	return FString::Printf(TEXT("HP %.0f%% 이하에서 1회, %.0f%% 이하에서 1회 %s를 켠다 (총 2회)"),
		FirstThreshold * 100.f, SecondThreshold * 100.f, *PendingKeyName.ToString());
}

bool UBTService_TalisUltTrigger::ReadNumberVariable(const UObject* Object, FName VariableName, double& OutValue)
{
	if (!Object)
	{
		return false;
	}
	const FProperty* Prop = Object->GetClass()->FindPropertyByName(VariableName);
	const FNumericProperty* Num = Prop ? CastField<FNumericProperty>(Prop) : nullptr;
	if (!Num)
	{
		return false;
	}
	const void* Ptr = Num->ContainerPtrToValuePtr<void>(Object);
	OutValue = Num->IsFloatingPoint() ? Num->GetFloatingPointPropertyValue(Ptr) : static_cast<double>(Num->GetSignedIntPropertyValue(Ptr));
	return true;
}

void UBTService_TalisUltTrigger::TickNode(UBehaviorTreeComponent& OwnerComp, uint8* NodeMemory, float DeltaSeconds)
{
	Super::TickNode(OwnerComp, NodeMemory, DeltaSeconds);

	UBlackboardComponent* BB = OwnerComp.GetBlackboardComponent();
	const AAIController* AI = OwnerComp.GetAIOwner();
	const APawn* Pawn = AI ? AI->GetPawn() : nullptr;
	if (!BB || !Pawn)
	{
		return;
	}

	double Hp = 0.0;
	double MaxHp = 0.0;
	if (!ReadNumberVariable(Pawn, HpVariableName, Hp) || !ReadNumberVariable(Pawn, MaxHpVariableName, MaxHp) || MaxHp <= 0.0)
	{
		if (!bWarned)
		{
			bWarned = true;
			const FString Msg = FString::Printf(TEXT("[UltTrigger] %s에서 변수 %s / %s를 읽지 못함"),
				*GetNameSafe(Pawn), *HpVariableName.ToString(), *MaxHpVariableName.ToString());
			UE_LOG(LogUltTrigger, Warning, TEXT("%s"), *Msg);
			if (bShowDebugMessage && IsUltHudDebugOn() && GEngine)
			{
				GEngine->AddOnScreenDebugMessage(-1, 8.f, FColor::Red, Msg);
			}
		}
		return;
	}

	const float Ratio = static_cast<float>(Hp / MaxHp);
	const int32 Count = BB->GetValueAsInt(CountKeyName);
	const bool bPending = BB->GetValueAsBool(PendingKeyName);

	// 시험용: 보스 HP 퍼센트와 암막난격 상태를 화면 왼쪽 위에 계속 보여 준다 (촬영 때는 bShowHpLine을 끈다)
	if (bShowHpLine && IsUltHudDebugOn() && GEngine)
	{
		GEngine->AddOnScreenDebugMessage(HpLineKey, 0.35f, FColor::Cyan,
			FString::Printf(TEXT("보스 HP %.0f%%  |  암막난격 사용 %d/2  |  발동 표시 %s  (발동선 %.0f%% / %.0f%%)"),
				Ratio * 100.f, Count, bPending ? TEXT("ON") : TEXT("off"), FirstThreshold * 100.f, SecondThreshold * 100.f));
	}

	// 죽었거나 이미 발동 표시가 켜져 있으면 더 할 일이 없다
	if (bPending || BB->GetValueAsBool(DeadKeyName))
	{
		return;
	}

	const bool bFirst = (Count == 0 && Ratio <= FirstThreshold);
	const bool bSecond = (Count == 1 && Ratio <= SecondThreshold);
	if (bFirst || bSecond)
	{
		BB->SetValueAsBool(PendingKeyName, true);
		const FString Msg = FString::Printf(TEXT("[UltTrigger] 암막난격 발동 표시 ON (HP %.0f%%, 사용 횟수 %d)"), Ratio * 100.f, Count);
		UE_LOG(LogUltTrigger, Log, TEXT("%s"), *Msg);
		if (bShowDebugMessage && IsUltHudDebugOn() && GEngine)
		{
			GEngine->AddOnScreenDebugMessage(-1, 5.f, FColor::Yellow, Msg);
		}
	}
}

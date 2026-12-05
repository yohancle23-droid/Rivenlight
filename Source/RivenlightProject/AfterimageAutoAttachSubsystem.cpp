#include "AfterimageAutoAttachSubsystem.h"

#include "DashAfterimageComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Character.h"
#include "NiagaraSystem.h"

namespace
{
	// 이 글자가 클래스 이름에 들어 있으면 보스로 본다
	const TCHAR* BossClassKeyword = TEXT("TalisRibbon");
}

bool UAfterimageAutoAttachSubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

void UAfterimageAutoAttachSubsystem::OnWorldBeginPlay(UWorld& InWorld)
{
	Super::OnWorldBeginPlay(InWorld);

	// 맵에 미리 놓인 보스
	for (TActorIterator<ACharacter> It(&InWorld); It; ++It)
	{
		TryAttach(*It);
	}

	// 나중에 생기는 보스
	SpawnedHandle = InWorld.AddOnActorSpawnedHandler(
		FOnActorSpawned::FDelegate::CreateUObject(this, &UAfterimageAutoAttachSubsystem::TryAttach));
}

void UAfterimageAutoAttachSubsystem::Deinitialize()
{
	if (UWorld* World = GetWorld())
	{
		World->RemoveOnActorSpawnedHandler(SpawnedHandle);
	}
	Super::Deinitialize();
}

void UAfterimageAutoAttachSubsystem::TryAttach(AActor* Actor)
{
	if (!IsValid(Actor) || !Actor->IsA<ACharacter>())
	{
		return;
	}
	if (!Actor->GetClass()->GetName().Contains(BossClassKeyword))
	{
		return;
	}
	if (Actor->FindComponentByClass<UDashAfterimageComponent>())
	{
		return; // 이미 달려 있음
	}

	UDashAfterimageComponent* Comp = NewObject<UDashAfterimageComponent>(Actor, TEXT("BossDashAfterimage"));
	Comp->GhostColor = FLinearColor(4.0f, 0.25f, 0.15f, 1.f); // 붉은 잔상
	Comp->bLeanDuringDash = false;                            // 보스는 숙이지 않는다
	Comp->TablePrefix = TEXT("BOSS_DASH_");
	Comp->DefaultSpeedThreshold = 800.f;                      // 보스 돌진은 플레이어 대시보다 느릴 수 있어 낮게
	// 돌진 중 몸에서 뒤로 흩날리는 붉은 연기 (T-38, 도끼 팩 NS_Breath 복사본에서 Flame·Smoke만 남김)
	Comp->DashSmoke = LoadObject<UNiagaraSystem>(nullptr, TEXT("/Game/Characters/Enemies/TalisRibbon/FX/NS_BossDashSmoke.NS_BossDashSmoke"));
	Actor->AddInstanceComponent(Comp);
	Comp->RegisterComponent();

	UE_LOG(LogTemp, Log, TEXT("[잔상] 보스에 붉은 잔상 부품 붙임: %s"), *Actor->GetName());
}

#include "PerfectDodgeSubsystem.h"

#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"
#include "Animation/AnimNotifies/AnimNotifyState.h"
#include "Camera/CameraComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/PrimitiveComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "DamageFloaterSubsystem.h"
#include "DashAfterimageComponent.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Character.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/WorldSettings.h"
#include "HAL/PlatformTime.h"
#include "Kismet/GameplayStatics.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "HAL/IConsoleManager.h"
#include "InputCoreTypes.h"
#include "Materials/MaterialInterface.h"
#include "NiagaraComponent.h"
#include "NiagaraFunctionLibrary.h"
#include "NiagaraSystem.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "RivenSoundSubsystem.h"
#include "TableValueLibrary.h"

namespace PerfectDodge
{
	// 이 글자가 클래스 이름에 있으면 보스
	const TCHAR* BossClassKeyword = TEXT("TalisRibbon");

	// 몽타주의 판정 구간 알림 이름 (ANS_TraceWindow_C)
	const TCHAR* TraceWindowKeyword = TEXT("TraceWindow");

	// 구체를 만들 때 쓰는 빛 재질 = 대시 잔상 재질 재사용 (Color, Opacity 파라미터)
	const TCHAR* GlowMaterialPath = TEXT("/Game/Characters/PlayerAnims/FX/M_DashAfterimage.M_DashAfterimage");
	const FName ColorParam(TEXT("Color"));
	const FName OpacityParam(TEXT("Opacity"));

	const FLinearColor AxeColor(4.f, 0.35f, 0.1f, 1.f);       // 도끼 빛 (붉은 주황)
	const FLinearColor CrossColor(1.f, 0.08f, 0.04f, 1.f);    // 극한 회피 전조 십자
	const FLinearColor DodgeBlue(0.6f, 1.6f, 4.f, 1.f);       // 극한 회피 색

	// 이보다 빠르면 대시가 아니라 순간이동(부활 등)으로 본다
	constexpr float TeleportSpeed = 20000.f;

	// 흑백이 들어가고 빠지는 시간 (실제 초)
	constexpr float GrayInSeconds = 0.06f;
	constexpr float GrayOutSeconds = 0.3f;

	float Tune(const TCHAR* Suffix, float Default)
	{
		return UTableValueLibrary::GetTuning(FName(*(FString(TEXT("PERFECT_DODGE_")) + Suffix)), Default);
	}

	// 몸에 붙는 푸른 오라 (Niagara Examples 팩). 팩이 없으면 아무것도 안 하고 넘어간다
	const TCHAR* LightningPath = TEXT("/Game/NiagaraExamples/FX_Player/NS_Player_Buff_Looping.NS_Player_Buff_Looping");
}

using namespace PerfectDodge;

void UPerfectDodgeSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	// 번개 이펙트를 미리 읽어 둔다. 처음 터질 때 읽고 컴파일하느라 끊기는 걸 막는다
	LightningSys = LoadObject<UNiagaraSystem>(nullptr, LightningPath);
}

void UPerfectDodgeSubsystem::DebugDodge()
{
	ACharacter* Player = GetWorld() && GetWorld()->GetFirstPlayerController() ? Cast<ACharacter>(GetWorld()->GetFirstPlayerController()->GetPawn()) : nullptr;
	if (Player)
	{
		BeginPerfectDodge(Player, nullptr, 0.f, FPlatformTime::Seconds());
	}
}

void UPerfectDodgeSubsystem::DebugShadowStep()
{
	ACharacter* Player = GetWorld() && GetWorld()->GetFirstPlayerController() ? Cast<ACharacter>(GetWorld()->GetFirstPlayerController()->GetPawn()) : nullptr;
	FindBoss(FPlatformTime::Seconds());
	if (Player && Boss.IsValid())
	{
		CounterUntil = FPlatformTime::Seconds() + 1.0;
		TryShadowStep(Player);
	}
}

// 콘솔: PD.Dodge = 극한 회피 연출 바로 터뜨리기, PD.Shadow = 그림자 밟기 바로 터뜨리기 (시험·촬영 확인용)
static FAutoConsoleCommandWithWorld GPDDodgeCmd(TEXT("PD.Dodge"), TEXT("극한 회피 연출을 지금 바로 시험한다"),
	FConsoleCommandWithWorldDelegate::CreateLambda([](UWorld* World)
	{
		if (UPerfectDodgeSubsystem* Sub = World ? World->GetSubsystem<UPerfectDodgeSubsystem>() : nullptr)
		{
			Sub->DebugDodge();
		}
	}));
static FAutoConsoleCommandWithWorld GPDShadowCmd(TEXT("PD.Shadow"), TEXT("그림자 밟기를 지금 바로 시험한다"),
	FConsoleCommandWithWorldDelegate::CreateLambda([](UWorld* World)
	{
		if (UPerfectDodgeSubsystem* Sub = World ? World->GetSubsystem<UPerfectDodgeSubsystem>() : nullptr)
		{
			Sub->DebugShadowStep();
		}
	}));

bool UPerfectDodgeSubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

TStatId UPerfectDodgeSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UPerfectDodgeSubsystem, STATGROUP_Tickables);
}

void UPerfectDodgeSubsystem::Deinitialize()
{
	EndInvuln();
	EndSlow();
	EndGray();
	EndStepFx();
	RestoreBody();
	if (ACharacter* B = DebuffBoss.Get())
	{
		B->CustomTimeDilation = 1.f;
	}
	Super::Deinitialize();
}

ACharacter* UPerfectDodgeSubsystem::FindBoss(double Now)
{
	if (Boss.IsValid())
	{
		return Boss.Get();
	}
	if (Now - LastBossSearch < 1.0)
	{
		return nullptr; // 매 프레임 맵 전체를 뒤지지 않는다
	}
	LastBossSearch = Now;
	for (TActorIterator<ACharacter> It(GetWorld()); It; ++It)
	{
		if (It->GetClass()->GetName().Contains(BossClassKeyword))
		{
			Boss = *It;
			return *It;
		}
	}
	return nullptr;
}

auto UPerfectDodgeSubsystem::GetWindows(const UAnimMontage* Montage) -> const TArray<FHitWin>&
{
	if (const TArray<FHitWin>* Found = WindowCache.Find(Montage))
	{
		return *Found;
	}
	TArray<FHitWin>& Out = WindowCache.Add(Montage);
	if (Montage)
	{
		for (const FAnimNotifyEvent& N : Montage->Notifies)
		{
			if (!N.NotifyStateClass || !N.NotifyStateClass->GetClass()->GetName().Contains(TraceWindowKeyword))
			{
				continue;
			}
			FHitWin W;
			W.Start = N.GetTriggerTime();
			W.End = N.GetEndTriggerTime();
			bool bDuplicate = false;
			for (const FHitWin& E : Out)
			{
				if (FMath::Abs(E.Start - W.Start) < 0.02f)
				{
					bDuplicate = true; // 같은 구간에 겹쳐 둔 알림(왼손/오른손 등)은 하나로
				}
			}
			if (!bDuplicate && W.End > W.Start)
			{
				Out.Add(W);
			}
		}
		Out.Sort([](const FHitWin& A, const FHitWin& B) { return A.Start < B.Start; });

		FString List;
		for (const FHitWin& W : Out)
		{
			List += FString::Printf(TEXT(" %.2f~%.2f"), W.Start, W.End);
		}
		UE_LOG(LogTemp, Log, TEXT("[극한회피] 몽타주 %s 판정 구간 %d개:%s"), *Montage->GetName(), Out.Num(), *List);
	}
	return Out;
}

bool UPerfectDodgeSubsystem::GetBossAttack(ACharacter* InBoss, UAnimMontage*& OutMontage, float& OutPos, const TArray<FHitWin>*& OutWins)
{
	const USkeletalMeshComponent* Mesh = InBoss ? InBoss->GetMesh() : nullptr;
	UAnimInstance* Anim = Mesh ? Mesh->GetAnimInstance() : nullptr;
	UAnimMontage* M = Anim ? Anim->GetCurrentActiveMontage() : nullptr;
	if (!M)
	{
		return false;
	}
	const TArray<FHitWin>& Wins = GetWindows(M);
	if (Wins.Num() == 0)
	{
		return false; // 판정 구간이 없는 몽타주(피격, 기절 등)는 대상이 아니다
	}
	OutMontage = M;
	OutPos = Anim->Montage_GetPosition(M);
	OutWins = &Wins;
	return true;
}

void UPerfectDodgeSubsystem::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);

	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	const double Now = FPlatformTime::Seconds(); // 느려진 동안에도 실제 시간 기준
	APlayerController* PC = World->GetFirstPlayerController();
	ACharacter* Player = PC ? Cast<ACharacter>(PC->GetPawn()) : nullptr;
	ACharacter* B = FindBoss(Now);

	UpdateBossFacing(B, Player, DeltaTime);
	UpdateTelegraph(B, Now);
	UpdateStep(Now);
	UpdateStepFx(Now);
	ApplyCameraAdditive(Now);
	if (Player)
	{
		UpdateDashDetect(Player, B, DeltaTime, Now);
	}
	UpdateEffects(B, Now);
	UpdateShield(B);
	UpdateDodgeBody(Now);
}

// ---------------- 방어막 ----------------

void UPerfectDodgeSubsystem::UpdateShield(ACharacter* InBoss)
{
	// 무적 중에는 보스 트레이스가 플레이어를 못 찾아 피해·피격 동작이 없다. "닿았다"는 여기서 따로 본다
	ACharacter* P = bInvulnerable ? InvulnPlayer.Get() : nullptr;
	UAnimMontage* M = nullptr;
	float Pos = 0.f;
	const TArray<FHitWin>* Wins = nullptr;
	int32 Win = -1;
	if (P && InBoss && GetBossAttack(InBoss, M, Pos, Wins))
	{
		for (int32 i = 0; i < Wins->Num(); ++i)
		{
			if (Pos >= (*Wins)[i].Start && Pos <= (*Wins)[i].End)
			{
				Win = i;
			}
		}
	}
	if (Win < 0)
	{
		ShieldWeaponPrev.Reset();
		if (!P)
		{
			ShieldMontage = nullptr;
		}
		return;
	}
	// 같은 타에는 한 번만 (같은 공격이 처음부터 다시 틀어지면 새로 본다)
	if (ShieldMontage.Get() == M && ShieldWin == Win && Pos >= ShieldLastPos)
	{
		ShieldLastPos = Pos;
		return;
	}

	// 1) 도끼가 지난 프레임에서 지금까지 지나간 선이 플레이어 몸(세로 선)에 가까운가
	const FVector Center = P->GetActorLocation();
	const float HalfHeight = P->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
	const float Radius = P->GetCapsuleComponent()->GetScaledCapsuleRadius();
	const FVector Top = Center + FVector(0.f, 0.f, HalfHeight);
	const FVector Bottom = Center - FVector(0.f, 0.f, HalfHeight);
	bool bByWeapon = false;
	TArray<UStaticMeshComponent*> Weapons;
	InBoss->GetComponents<UStaticMeshComponent>(Weapons);
	for (UStaticMeshComponent* W : Weapons)
	{
		if (!W || !W->GetStaticMesh() || !W->IsAttachedTo(InBoss->GetMesh()))
		{
			continue;
		}
		const FVector Now3 = W->Bounds.Origin;
		const FVector* Prev = ShieldWeaponPrev.Find(W);
		FVector OnWeapon, OnBody;
		FMath::SegmentDistToSegmentSafe(Prev ? *Prev : Now3, Now3, Bottom, Top, OnWeapon, OnBody);
		bByWeapon |= FVector::Dist(OnWeapon, OnBody) <= Radius + W->Bounds.SphereRadius * 0.6f;
		ShieldWeaponPrev.Add(W, Now3);
	}
	// 2) 도끼 위치로 못 잡아도, 타격 중에 보스 바로 앞에 서 있으면 맞을 자리로 본다
	const FVector ToPlayer = (Center - InBoss->GetActorLocation()).GetSafeNormal2D();
	const bool bInFront = FVector::Dist2D(Center, InBoss->GetActorLocation()) <= Tune(TEXT("SHIELD_REACH"), 260.f)
		&& FVector::DotProduct(InBoss->GetActorForwardVector().GetSafeNormal2D(), ToPlayer) > 0.5f;
	if (!bByWeapon && !bInFront)
	{
		return;
	}

	ShieldMontage = M;
	ShieldWin = Win;
	ShieldLastPos = Pos;
	if (UDamageFloaterSubsystem* Floater = GetWorld() ? GetWorld()->GetSubsystem<UDamageFloaterSubsystem>() : nullptr)
	{
		// 보스 쪽으로 몸 앞에 세운다
		Floater->ShowShield(Center - ToPlayer * 60.f, FLinearColor(0.3f, 0.7f, 1.f, 1.f), Tune(TEXT("SHIELD_SECONDS"), 0.4f));
	}
	URivenSoundSubsystem::Play(this, TEXT("HitArmor"));
	DebugLine(FString::Printf(TEXT("[극한회피] 방어막  %s %d타 (%s)"), *M->GetName(), Win + 1,
		bByWeapon ? TEXT("도끼") : TEXT("앞")), FColor::Cyan);
}

// ---------------- 보스 몸 방향 ----------------

void UPerfectDodgeSubsystem::UpdateBossFacing(ACharacter* InBoss, ACharacter* Player, float DeltaTime)
{
	UAnimMontage* M = nullptr;
	float Pos = 0.f;
	const TArray<FHitWin>* Wins = nullptr;
	UCharacterMovementComponent* Move = InBoss ? InBoss->GetCharacterMovement() : nullptr;
	// 전조 동안에는 반드시 플레이어를 보게, 뒤에 있어도 전조 안에 다 도는 속도(720도/초 = 반 바퀴 0.25초)
	const float Rate = UTableValueLibrary::GetTuning(TEXT("BOSS_ATTACK_TURN_RATE"), 720.f);
	// 돌진 베기도 전조 동안에는 본다. 돌진 경로는 돌진 태스크가 정하므로 여기서는 몸 방향만 돌린다
	const bool bAttacking = Move && Player && Rate > 0.f && GetBossAttack(InBoss, M, Pos, Wins);

	// 공격하는 동안은 엔진의 자동 회전(컨트롤러 방향 따라 돌기)을 꺼야 아래의 "방향 고정"이 지켜진다
	if (!bAttacking)
	{
		if (bFacingOverride && Move)
		{
			Move->bUseControllerDesiredRotation = true;
		}
		bFacingOverride = false;
		return;
	}
	if (!bFacingOverride && Move->bUseControllerDesiredRotation)
	{
		Move->bUseControllerDesiredRotation = false;
		bFacingOverride = true;
	}

	if (Pos > Wins->Last().End)
	{
		return; // 후딜에는 돌지 않는다 (반격 틈)
	}
	const float Lead = UTableValueLibrary::GetTuning(TEXT("BOSS_ATTACK_TURN_LOCK_LEAD"), 0.15f);
	for (const FHitWin& W : *Wins)
	{
		if (Pos >= W.Start - Lead && Pos <= W.End)
		{
			return; // 휘두르는 동안은 방향 고정 → 옆으로 빠지면 피해진다
		}
	}
	const FVector To = Player->GetActorLocation() - InBoss->GetActorLocation();
	if (To.SizeSquared2D() < 1.f)
	{
		return;
	}
	FRotator Rot = InBoss->GetActorRotation();
	// 그림자 밟기로 느려진 동안에는 도는 속도도 같이 느려진다
	Rot.Yaw = FMath::FixedTurn(Rot.Yaw, To.Rotation().Yaw, Rate * DeltaTime * InBoss->CustomTimeDilation);
	InBoss->SetActorRotation(Rot);
}

// ---------------- 전조 ----------------

void UPerfectDodgeSubsystem::PickChosenWindow(const UAnimMontage* Montage, const TArray<FHitWin>& Wins)
{
	// 이 공격의 타마다 확률을 굴리고, 당첨된 타가 여럿이면 그중 하나만 고른다 (한 공격에 십자 전조는 최대 1타)
	const float Chance = Tune(TEXT("TELEGRAPH_CHANCE"), 15.f);
	TArray<int32> Won;
	for (int32 i = 0; i < Wins.Num(); ++i)
	{
		if (FMath::FRandRange(0.f, 100.f) < Chance)
		{
			Won.Add(i);
		}
	}
	ChosenWin = Won.Num() > 0 ? Won[FMath::RandRange(0, Won.Num() - 1)] : -1;
	bCrossShown = false;
	DebugLine(ChosenWin >= 0
		? FString::Printf(TEXT("[극한회피] 십자 전조 당첨: %s %d타"), *Montage->GetName(), ChosenWin + 1)
		: FString::Printf(TEXT("[극한회피] 십자 전조 없음: %s"), *Montage->GetName()), FColor::Silver);
}

void UPerfectDodgeSubsystem::UpdateTelegraph(ACharacter* InBoss, double Now)
{
	UAnimMontage* M = nullptr;
	float Pos = 0.f;
	const TArray<FHitWin>* Wins = nullptr;
	if (!(InBoss && GetBossAttack(InBoss, M, Pos, Wins)))
	{
		TeleMontage = nullptr;
		TeleLastPos = -1.f;
		ChosenWin = -1;
		return;
	}

	// 새 공격이 시작됐거나 처음부터 다시 틀면 이번 공격의 십자 전조 타를 새로 뽑는다
	const bool bNewAttack = (M != TeleMontage.Get() || Pos < TeleLastPos);
	if (bNewAttack)
	{
		PickChosenWindow(M, *Wins);
		// 돌진 공격이면 달려드는 소리
		if (M->GetName().Contains(TEXT("Dash")))
		{
			URivenSoundSubsystem::Play(this, TEXT("BossCharge"));
		}
	}
	// 타격 구간이 시작되기 직전(0.04초 전)을 지나는 순간 도끼 휘두르는 소리
	{
		const float Prev = bNewAttack ? -1.f : TeleLastPos;
		for (const FHitWin& W : *Wins)
		{
			const float SwingAt = W.Start - 0.04f;
			if (Prev < SwingAt && Pos >= SwingAt)
			{
				URivenSoundSubsystem::Play(this, TEXT("AxeSwing"));
			}
		}
	}
	TeleMontage = M;
	TeleLastPos = Pos;

	// 1) 모든 패턴: 타격 AXE_LEAD초 전부터 타격이 끝날 때까지 무기가 붉게 빛난다
	const float AxeLead = Tune(TEXT("AXE_LEAD"), 0.3f);
	bool bAxeActive = false;
	for (const FHitWin& W : *Wins)
	{
		if (Pos >= W.Start - AxeLead && Pos <= W.End)
		{
			bAxeActive = true;
		}
	}
	if (bAxeActive && Now - LastAxeGhost >= 0.03)
	{
		if (UDashAfterimageComponent* Ghost = InBoss->FindComponentByClass<UDashAfterimageComponent>())
		{
			const int32 Copied = Ghost->SpawnGhostEx(AxeColor, Tune(TEXT("AXE_OPACITY"), 0.9f), 0.12f, true);
			if (!bLoggedAxe)
			{
				bLoggedAxe = true;
				UE_LOG(LogTemp, Log, TEXT("[극한회피] 도끼 빛: 복사된 무기 %d개 (0이면 무기가 스태틱 메시가 아니라 빛이 안 보임)"), Copied);
			}
		}
		LastAxeGhost = Now;
	}

	// 2) 극한 회피용 십자 섬광: 당첨된 타 하나만
	if (ChosenWin >= 0 && ChosenWin < Wins->Num() && !bCrossShown)
	{
		const float S = (*Wins)[ChosenWin].Start;
		const float T = FMath::Max(0.f, S - Tune(TEXT("TELEGRAPH_LEAD"), 0.35f));
		if (Pos >= T && Pos < S)
		{
			bCrossShown = true;
				URivenSoundSubsystem::Play(this, TEXT("CrossWarn"));
			FVector At = InBoss->GetActorLocation() + FVector(0.f, 0.f, 60.f);
			USkeletalMeshComponent* Mesh = InBoss->GetMesh();
			if (Mesh && Mesh->DoesSocketExist(TEXT("head")))
			{
				At = Mesh->GetSocketLocation(TEXT("head"));
			}
			if (UDamageFloaterSubsystem* Floater = GetWorld() ? GetWorld()->GetSubsystem<UDamageFloaterSubsystem>() : nullptr)
			{
				Floater->ShowCrossFlare(At, CrossColor, Tune(TEXT("TELEGRAPH_SECONDS"), 0.45f));
				// 대시 키(Space) 버튼이 이 타의 판정이 끝날 때까지 푸르게 깜빡인다
				Floater->ShowDashPrompt((S - Pos) + Tune(TEXT("POST"), 0.15f) + 0.1f);
			}
		}
	}
}

// ---------------- 판정 ----------------

void UPerfectDodgeSubsystem::UpdateDashDetect(ACharacter* Player, ACharacter* InBoss, float DeltaTime, double Now)
{
	// 극한 회피 키 = Left Shift (대시는 Space라서 따로 간다). 눌린 순간 한 번만 판정한다.
	// 키 입력은 입력 매핑 없이 컨트롤러의 키 상태를 직접 읽는다 (블루프린트를 건드리지 않기 위해)
	const APlayerController* PC = Cast<APlayerController>(Player->GetController());
	const bool bDown = PC && PC->IsInputKeyDown(EKeys::LeftShift);
	if (bDown && !bPlayerDashing && !bStepping)
	{
		OnDashStart(Player, InBoss, Now);
	}
	bPlayerDashing = bDown; // 여기서는 "Left Shift가 눌려 있던 상태"를 뜻한다
}

void UPerfectDodgeSubsystem::OnDashStart(ACharacter* Player, ACharacter* InBoss, double Now)
{
	if (!InBoss)
	{
		return;
	}

	UAnimMontage* M = nullptr;
	float Pos = 0.f;
	const TArray<FHitWin>* Wins = nullptr;
	if (!GetBossAttack(InBoss, M, Pos, Wins))
	{
		return; // 보스가 판정 구간이 있는 공격 중이 아니면 그냥 대시
	}
	if (bInvulnerable && M == InvulnMontage.Get())
	{
		return; // 이미 회피에 성공한 공격
	}

	const float Dist = FVector::Dist2D(Player->GetActorLocation(), InBoss->GetActorLocation());
	const float Range = Tune(TEXT("RANGE"), 500.f);
	const float Pre = Tune(TEXT("PRE"), 0.3f);
	const float Post = Tune(TEXT("POST"), 0.15f);

	for (int32 i = 0; i < Wins->Num(); ++i)
	{
		const FHitWin& W = (*Wins)[i];
		if (Pos < W.Start - Pre || Pos > W.Start + Post)
		{
			continue;
		}
		if (i != ChosenWin)
		{
			DebugLine(FString::Printf(TEXT("[극한회피] 일반 대시: %s %d타는 십자 전조 없음"), *M->GetName(), i + 1), FColor::Silver);
		}
		else if (Dist > Range)
		{
			DebugLine(FString::Printf(TEXT("[극한회피] 실패: 멀다  거리 %.0f > %.0f"), Dist, Range), FColor::Orange);
		}
		else
		{
			DebugLine(FString::Printf(TEXT("[극한회피] 성공  %s %d타  몽타주 %.2f초 (구간 %.2f~%.2f)  거리 %.0f"),
				*M->GetName(), i + 1, Pos, W.Start - Pre, W.Start + Post, Dist), FColor::Cyan);
			BeginPerfectDodge(Player, M, Pos, Now);
		}
		return;
	}
	if (ChosenWin >= 0)
	{
		DebugLine(FString::Printf(TEXT("[극한회피] 실패: 타이밍  몽타주 %.2f초  거리 %.0f"), Pos, Dist), FColor::Orange);
	}
}

void UPerfectDodgeSubsystem::BeginPerfectDodge(ACharacter* Player, UAnimMontage* Montage, float Pos, double Now)
{
	UWorld* World = GetWorld();

	// 무적: 회피한 공격이 끝날 때까지(연타의 남은 타 포함) + 그림자 밟기를 쓸 수 있는 시간
	if (!bInvulnerable)
	{
		bPrevCanBeDamaged = Player->CanBeDamaged();
	}
	bInvulnerable = true;
	InvulnPlayer = Player;
	Player->SetCanBeDamaged(false);
	// 피해는 엔진 Apply Damage가 아니라 보스 트레이스(오브젝트 타입 검사) -> 블루프린트 TakeDamage로 들어오므로
	// CanBeDamaged로는 막히지 않는다. 피격 판정 컴포넌트의 오브젝트 타입을 바꿔 보스 트레이스가 못 찾게 한다 (피격 리액션도 안 생김)
	HideFromTraces(Player);
	InvulnMontage = Montage;
	InvulnLastPos = Pos;
	InvulnHoldUntil = Now + Tune(TEXT("COUNTER_SECONDS"), 1.2f);
	InvulnCapSeconds = Now + Tune(TEXT("INVULN_MAX_SECONDS"), 6.f);

	// 세상 느리게, 플레이어는 제 속도
	SlowScale = FMath::Clamp(Tune(TEXT("SLOW_SCALE"), 0.25f), 0.05f, 1.f);
	const float SlowSeconds = Tune(TEXT("SLOW_SECONDS"), 0.8f);
	SlowEnd = Now + SlowSeconds;
	UGameplayStatics::SetGlobalTimeDilation(World, SlowScale);
	URivenSoundSubsystem::Play(this, TEXT("DodgeSuccess"));
	URivenSoundSubsystem::Play(this, TEXT("SlowIn"), 1.f, 0.05f);
	Player->CustomTimeDilation = Tune(TEXT("PLAYER_RATE"), 1.f) / SlowScale;
	SlowPlayer = Player;
	bSlowOn = true;

	BeginGray(Player, Now, SlowSeconds);

	// 극한 회피 연출: 글자 + 푸른 몸 빛 + 푸른 구체 + 푸른 전기 + 발밑 고리 + 푸른 빛줄기
	const FVector Loc = Player->GetActorLocation();
	ShowLabel(Loc + FVector(0.f, 0.f, 120.f), TEXT("극한 회피"), FLinearColor(0.92f, 0.97f, 1.f, 1.f), FLinearColor(0.15f, 0.5f, 1.f, 0.95f));
	BeginDodgeBody(Player, Now, SlowSeconds, DodgeBlue);
	if (UDamageFloaterSubsystem* Floater = World ? World->GetSubsystem<UDamageFloaterSubsystem>() : nullptr)
	{
		// 레퍼런스: 캐릭터 둘레에 세워진 얇은 고리 + 가로로 긴 푸른 선 하나
		Floater->ShowRing(Loc, FLinearColor(0.75f, 0.92f, 1.f, 1.f), 0.55f, true);
		Floater->ShowCrossFlare(Loc, FLinearColor(0.3f, 0.7f, 1.f, 1.f), 0.4f, true);
		Floater->ShowLightning(Loc, FLinearColor(0.3f, 0.7f, 1.f, 1.f), 0.6f);
	}

	// 몸에 붙어 따라다니는 푸른 오라 (NiagaraExamples의 NS_Player_Buff_Looping). 표 PERFECT_DODGE_NIAGARA 0이면 끔
	if (Tune(TEXT("NIAGARA"), 1.f) > 0.5f && LightningSys && Player->GetMesh())
	{
		if (UNiagaraComponent* Old = AuraComp.Get())
		{
			Old->DestroyComponent();
		}
		UNiagaraComponent* Aura = UNiagaraFunctionLibrary::SpawnSystemAttached(LightningSys, Player->GetMesh(), NAME_None,
			FVector::ZeroVector, FRotator::ZeroRotator, EAttachLocation::KeepRelativeOffset, true);
		if (Aura)
		{
			Aura->SetWorldScale3D(FVector(Tune(TEXT("NIAGARA_SCALE"), 1.f)));
			// 세상이 느려진 동안 이펙트도 같이 느려져 뭉개져 보이므로, 보통 속도로 보이게 배율을 보정한다
			Aura->SetCustomTimeDilation(1.f / SlowScale);
			AuraComp = Aura;
		}
	}

	CounterUntil = Now + Tune(TEXT("COUNTER_SECONDS"), 1.2f);
}

void UPerfectDodgeSubsystem::BeginGray(ACharacter* Player, double Now, float Seconds)
{
	// 플레이어 카메라의 후처리 채도를 내린다
	UCameraComponent* Cam = Player ? Player->FindComponentByClass<UCameraComponent>() : nullptr;
	if (!Cam)
	{
		return;
	}
	if (!bGrayOn)
	{
		bPrevSatOverride = Cam->PostProcessSettings.bOverride_ColorSaturation;
		PrevSaturation = Cam->PostProcessSettings.ColorSaturation;
		bPrevBloomOverride = Cam->PostProcessSettings.bOverride_BloomIntensity;
		PrevBloomIntensity = Cam->PostProcessSettings.BloomIntensity;
		GrayStart = Now;
	}
	GrayCamera = Cam;
	bGrayOn = true;
	GrayEnd = FMath::Max(GrayEnd, Now + Seconds);
}

// ---------------- 몸 빛 + 구체 ----------------

void UPerfectDodgeSubsystem::BeginDodgeBody(ACharacter* Player, double Now, float Seconds, const FLinearColor& Color)
{
	// 몸 빛: 잔상을 매 프레임 겹쳐서 몸이 빛나 보이게
	GlowPlayer = Player;
	// 색 밝기에 배율을 곱한다 (1보다 크면 더 환하게 번진다). 표 PERFECT_DODGE_BODY_GLOW
	const float GlowK = FMath::Max(Tune(TEXT("BODY_GLOW"), 2.5f), 0.1f);
	BodyGlowColor = FLinearColor(Color.R * GlowK, Color.G * GlowK, Color.B * GlowK, Color.A);
	BodyGlowUntil = Now + Seconds;

	// 진짜 몸과 무기를 숨긴다 (HiddenInGame: 잔상이 무기를 복사할 때 보이는 것으로 인식하도록 Visible은 그대로 둔다)
	// 대신 이번 프레임에 푸른 복사본을 바로 만들어 한 프레임도 비지 않게 한다
	if (!bBodyHidden && Player && Player->GetMesh())
	{
		if (UDashAfterimageComponent* Ghost = Player->FindComponentByClass<UDashAfterimageComponent>())
		{
			Ghost->SpawnGhostEx(BodyGlowColor, 0.95f, 0.15f, false);
			LastBodyGhost = Now;
			USkeletalMeshComponent* Mesh = Player->GetMesh();
			Mesh->SetHiddenInGame(true, false);
			HiddenMesh = Mesh;
			HiddenWeapons.Reset();
			TArray<UStaticMeshComponent*> Weapons;
			Player->GetComponents<UStaticMeshComponent>(Weapons);
			for (UStaticMeshComponent* W : Weapons)
			{
				if (W && W->IsAttachedTo(Mesh) && !W->bHiddenInGame)
				{
					W->SetHiddenInGame(true, false);
					HiddenWeapons.Add(W);
				}
			}
			bBodyHidden = true;
		}
	}
}

void UPerfectDodgeSubsystem::RestoreBody()
{
	if (!bBodyHidden)
	{
		return;
	}
	if (USkeletalMeshComponent* Mesh = HiddenMesh.Get())
	{
		Mesh->SetHiddenInGame(false, false);
	}
	for (const TWeakObjectPtr<UStaticMeshComponent>& W : HiddenWeapons)
	{
		if (UStaticMeshComponent* Comp = W.Get())
		{
			Comp->SetHiddenInGame(false, false);
		}
	}
	HiddenWeapons.Reset();
	HiddenMesh = nullptr;
	bBodyHidden = false;
	if (UNiagaraComponent* Aura = AuraComp.Get())
	{
		Aura->Deactivate();
	}
	AuraComp = nullptr;
}

void UPerfectDodgeSubsystem::UpdateDodgeBody(double Now)
{
	ACharacter* P = GlowPlayer.Get();
	if (P && Now < BodyGlowUntil)
	{
		// 매 프레임 복사본을 새로 만들어, 몸 자리는 푸른 몸이 채우고 지나간 자리엔 잔상이 꼬리처럼 남게 한다
		if (UDashAfterimageComponent* Ghost = P->FindComponentByClass<UDashAfterimageComponent>())
		{
			Ghost->SpawnGhostEx(BodyGlowColor, 0.95f, 0.15f, false);
		}
		LastBodyGhost = Now;
	}
	else
	{
		RestoreBody();
	}
}

// ---------------- 효과 유지/해제 ----------------

void UPerfectDodgeSubsystem::UpdateEffects(ACharacter* InBoss, double Now)
{
	// 무적: 회피한 공격과 그림자 밟기가 모두 끝나면 해제 (INVULN_MAX_SECONDS는 안전장치)
	if (bInvulnerable)
	{
		UAnimMontage* M = nullptr;
		float Pos = 0.f;
		const TArray<FHitWin>* Wins = nullptr;
		const bool bSameAttack = InBoss && GetBossAttack(InBoss, M, Pos, Wins)
			&& M == InvulnMontage.Get() && Pos >= InvulnLastPos - 0.05f;
		if (bSameAttack)
		{
			InvulnLastPos = Pos;
		}
		else
		{
			InvulnMontage = nullptr; // 그 공격은 끝났다
		}
		if ((!bSameAttack && !bStepping && Now >= InvulnHoldUntil) || Now > InvulnCapSeconds)
		{
			EndInvuln();
		}
	}

	// 느리게: 다른 곳(히트스톱)이 세상 시간을 바꿨으면 플레이어 배율도 평소로 돌린다
	if (bSlowOn)
	{
		ACharacter* P = SlowPlayer.Get();
		const AWorldSettings* WS = GetWorld() ? GetWorld()->GetWorldSettings() : nullptr;
		const bool bStillOurs = WS && FMath::IsNearlyEqual(WS->TimeDilation, SlowScale, 0.001f);
		if (Now >= SlowEnd || !P)
		{
			EndSlow();
		}
		else
		{
			P->CustomTimeDilation = bStillOurs ? Tune(TEXT("PLAYER_RATE"), 1.f) / SlowScale : 1.f;
		}
	}

	// 그림자 밟기 디버프: 보스 행동 속도
	if (bBossSlowOn && Now >= BossSlowUntil)
	{
		bBossSlowOn = false;
		if (ACharacter* B = DebuffBoss.Get())
		{
			B->CustomTimeDilation = 1.f;
		}
		DebugLine(TEXT("[극한회피] 보스 느려짐 끝"), FColor::Purple);
	}

	// 흑백: 빠르게 들어가고, 끝날 때 맞춰 빠진다
	if (bGrayOn)
	{
		UCameraComponent* Cam = GrayCamera.Get();
		if (!Cam || Now >= GrayEnd)
		{
			EndGray();
		}
		else
		{
			const float In = FMath::Clamp(float((Now - GrayStart) / GrayInSeconds), 0.f, 1.f);
			const float Out = FMath::Clamp(float((GrayEnd - Now) / GrayOutSeconds), 0.f, 1.f);
			const float Sat = 1.f - FMath::Clamp(Tune(TEXT("GRAY"), 1.f), 0.f, 1.f) * FMath::Min(In, Out);
			Cam->PostProcessSettings.bOverride_ColorSaturation = true;
			Cam->PostProcessSettings.ColorSaturation = FVector4(Sat, Sat, Sat, 1.f);
			// 빛 번짐: 밝은 푸른 몸이 흰 실루엣으로만 보이지 않고 주변으로 번져 "빛나 보이게" 블룸을 올린다. 표 BLOOM 0이면 끔
			const float Bloom = Tune(TEXT("BLOOM"), 4.f);
			if (Bloom > 0.f)
			{
				Cam->PostProcessSettings.bOverride_BloomIntensity = true;
				Cam->PostProcessSettings.BloomIntensity = FMath::Lerp(PrevBloomIntensity, Bloom, FMath::Min(In, Out));
			}
		}
	}
}

void UPerfectDodgeSubsystem::EndInvuln()
{
	if (!bInvulnerable)
	{
		return;
	}
	bInvulnerable = false;
	if (ACharacter* P = InvulnPlayer.Get())
	{
		P->SetCanBeDamaged(bPrevCanBeDamaged);
	}
	RestoreTraceTypes();
	InvulnPlayer = nullptr;
	InvulnMontage = nullptr;
}

// 무적 동안 캡슐·메시·Hurtbox의 오브젝트 타입을 보스 트레이스가 찾지 않는 종류(Destructible)로 바꿔 둔다.
// 바닥·벽은 모든 종류를 막는 설정이라 이동은 그대로다.
void UPerfectDodgeSubsystem::HideFromTraces(ACharacter* Player)
{
	if (!Player || SwappedTypes.Num() > 0)
	{
		return;
	}
	TArray<UPrimitiveComponent*> Comps;
	Player->GetComponents<UPrimitiveComponent>(Comps);
	for (UPrimitiveComponent* C : Comps)
	{
		if (!C)
		{
			continue;
		}
		const bool bIsBody = C == Player->GetCapsuleComponent() || C == Player->GetMesh();
		const bool bIsHurtbox = C->GetName().Contains(TEXT("Hurtbox"));
		if (!bIsBody && !bIsHurtbox)
		{
			continue;
		}
		FSwappedType S;
		S.Comp = C;
		S.Prev = C->GetCollisionObjectType();
		SwappedTypes.Add(S);
		C->SetCollisionObjectType(ECC_Destructible);
	}
}

void UPerfectDodgeSubsystem::RestoreTraceTypes()
{
	for (const FSwappedType& S : SwappedTypes)
	{
		if (UPrimitiveComponent* C = S.Comp.Get())
		{
			C->SetCollisionObjectType(S.Prev);
		}
	}
	SwappedTypes.Reset();
}

void UPerfectDodgeSubsystem::EndSlow()
{
	if (!bSlowOn)
	{
		return;
	}
	bSlowOn = false;
	URivenSoundSubsystem::Play(this, TEXT("SlowOut"));
	// 세상 시간은 우리가 바꾼 값 그대로일 때만 되돌린다 (히트스톱이 바꿔 놓은 값은 건드리지 않음)
	UWorld* World = GetWorld();
	const AWorldSettings* WS = World ? World->GetWorldSettings() : nullptr;
	if (WS && FMath::IsNearlyEqual(WS->TimeDilation, SlowScale, 0.001f))
	{
		UGameplayStatics::SetGlobalTimeDilation(World, 1.f);
	}
	if (ACharacter* P = SlowPlayer.Get())
	{
		P->CustomTimeDilation = 1.f;
	}
	SlowPlayer = nullptr;
}

void UPerfectDodgeSubsystem::EndGray()
{
	if (!bGrayOn)
	{
		return;
	}
	bGrayOn = false;
	GrayEnd = 0.0;
	if (UCameraComponent* Cam = GrayCamera.Get())
	{
		Cam->PostProcessSettings.bOverride_ColorSaturation = bPrevSatOverride;
		Cam->PostProcessSettings.ColorSaturation = PrevSaturation;
		Cam->PostProcessSettings.bOverride_BloomIntensity = bPrevBloomOverride;
		Cam->PostProcessSettings.BloomIntensity = PrevBloomIntensity;
	}
	GrayCamera = nullptr;
}

// ---------------- 그림자 밟기 ----------------

float UPerfectDodgeSubsystem::GetDamageTakenMult(const AActor* Target) const
{
	if (Target && Target == DebuffBoss.Get() && FPlatformTime::Seconds() < DamageDebuffUntil)
	{
		return Tune(TEXT("DEBUFF_DAMAGE_MULT"), 1.6f);
	}
	return 1.f;
}

bool UPerfectDodgeSubsystem::TryShadowStep(ACharacter* Player)
{
	const double Now = FPlatformTime::Seconds();
	ACharacter* B = Boss.Get();
	if (!Player || !B || Now > CounterUntil)
	{
		return false;
	}
	CounterUntil = 0.0; // 한 번만
	URivenSoundSubsystem::Play(this, TEXT("ShadowStep"));

	// 지금 서 있는 쪽에서 보스 앞 STEP_STOP cm까지 파고든다 (등 뒤로 가지 않음)
	const FVector BossLoc = B->GetActorLocation();
	const FVector From = Player->GetActorLocation();
	FVector Dir = (From - BossLoc).GetSafeNormal2D();
	if (Dir.IsNearlyZero())
	{
		Dir = B->GetActorForwardVector().GetSafeNormal2D();
	}
	FVector To = BossLoc + Dir * Tune(TEXT("STEP_STOP"), 130.f);
	To.Z = From.Z;

	FRotator Face = (BossLoc - From).Rotation();
	Face.Pitch = 0.f;
	Face.Roll = 0.f;
	Player->SetActorRotation(Face);

	if (FVector::Dist2D(From, To) > 20.f && FVector::Dist2D(From, BossLoc) > FVector::Dist2D(To, BossLoc))
	{
		bStepping = true;
		StepPlayer = Player;
		StepFrom = From;
		StepTo = To;
		StepStart = Now;
		StepSeconds = FMath::Max(Tune(TEXT("STEP_SECONDS"), 0.12f), 0.01f);
	}

	// 연출: 흑백 + 속도선·어두운 가장자리·시야각 + 검은 그림자 연기 + 글자 (번개·보라 구체는 뺌: 포커싱이 흐트러진다는 사용자 판단)
	const float FxSeconds = Tune(TEXT("STEP_FX_SECONDS"), 1.3f);
	// 파고드는 연출 동안에는 맞지 않는다
	if (bInvulnerable)
	{
		InvulnHoldUntil = FMath::Max(InvulnHoldUntil, Now + FxSeconds);
		InvulnCapSeconds = FMath::Max(InvulnCapSeconds, InvulnHoldUntil);
	}
	BeginGray(Player, Now, FxSeconds);
	BeginStepFx(Player, Now, FxSeconds);
	ShowLabel(Player->GetActorLocation() + FVector(0.f, 0.f, 120.f), TEXT("그림자 밟기"), FLinearColor(0.95f, 0.95f, 0.97f, 1.f), FLinearColor(0.05f, 0.05f, 0.08f, 0.95f));
	if (UDamageFloaterSubsystem* Floater = GetWorld() ? GetWorld()->GetSubsystem<UDamageFloaterSubsystem>() : nullptr)
	{
		Floater->ShowShadowSmoke(Player->GetActorLocation() + FVector(0.f, 0.f, 40.f), FxSeconds);
	}

	// 디버프: 보스 행동 속도 감소 + 받는 피해 증가
	DebuffBoss = B;
	const float SlowScaleBoss = FMath::Clamp(Tune(TEXT("DEBUFF_SLOW_SCALE"), 0.5f), 0.05f, 1.f);
	B->CustomTimeDilation = SlowScaleBoss;
	BossSlowUntil = Now + Tune(TEXT("DEBUFF_SLOW_SECONDS"), 3.f);
	bBossSlowOn = true;
	DamageDebuffUntil = Now + Tune(TEXT("DEBUFF_DAMAGE_SECONDS"), 15.f);

	DebugLine(FString::Printf(TEXT("[극한회피] 그림자 밟기  파고들기 %.0fcm  보스 속도 x%.2f %.0f초, 받는 피해 x%.2f %.0f초"),
		bStepping ? FVector::Dist2D(From, To) : 0.f, SlowScaleBoss, Tune(TEXT("DEBUFF_SLOW_SECONDS"), 3.f),
		Tune(TEXT("DEBUFF_DAMAGE_MULT"), 1.6f), Tune(TEXT("DEBUFF_DAMAGE_SECONDS"), 15.f)), FColor::Purple);

	return true;
}

void UPerfectDodgeSubsystem::UpdateStep(double Now)
{
	if (!bStepping)
	{
		return;
	}
	ACharacter* P = StepPlayer.Get();
	if (!P)
	{
		bStepping = false;
		return;
	}
	const float T = FMath::Clamp(float((Now - StepStart) / StepSeconds), 0.f, 1.f);
	// 처음에 빠르고 끝에서 멈추듯이
	const FVector Loc = FMath::Lerp(StepFrom, StepTo, FMath::InterpEaseOut(0.f, 1.f, T, 2.f));
	P->SetActorLocation(FVector(Loc.X, Loc.Y, P->GetActorLocation().Z), true);
	if (T >= 1.f)
	{
		bStepping = false;
		ShakeKickAt = Now;   // 파고든 순간 카메라가 한 번 더 크게 흔들림
		// 다 파고든 순간 보스 몸에 흰 섬광
		if (ACharacter* B = Boss.Get())
		{
			if (UDamageFloaterSubsystem* Floater = GetWorld() ? GetWorld()->GetSubsystem<UDamageFloaterSubsystem>() : nullptr)
			{
				const FVector At = B->GetActorLocation() + FVector(0.f, 0.f, 40.f);
				Floater->ShowCrossFlare(At, FLinearColor(1.f, 0.95f, 0.85f, 1.f), 0.3f);
			}
		}
	}
}

void UPerfectDodgeSubsystem::BeginStepFx(ACharacter* Player, double Now, float Seconds)
{
	UCameraComponent* Cam = Player ? Player->FindComponentByClass<UCameraComponent>() : nullptr;
	if (!Cam)
	{
		return;
	}
	if (!bStepFxOn)
	{
		BaseFov = Cam->FieldOfView;
		BaseCamLoc = Cam->GetRelativeLocation();
		BaseCamRot = Cam->GetRelativeRotation();
		bPrevVignetteOverride = Cam->PostProcessSettings.bOverride_VignetteIntensity;
		PrevVignette = Cam->PostProcessSettings.VignetteIntensity;
		bPrevBlurOverride = Cam->PostProcessSettings.bOverride_MotionBlurAmount;
		PrevBlur = Cam->PostProcessSettings.MotionBlurAmount;
	}
	StepFxCamera = Cam;
	bStepFxOn = true;
	StepFxStart = Now;
	StepFxEnd = Now + Seconds;
	ShakeKickAt = 0.0;

	// 화면 바깥에서 가운데로 몰리는 흰 속도선과 검은 그림자 줄기
	if (UDamageFloaterSubsystem* Floater = GetWorld() ? GetWorld()->GetSubsystem<UDamageFloaterSubsystem>() : nullptr)
	{
		Floater->ShowSpeedLines(Seconds);
	}
}

void UPerfectDodgeSubsystem::UpdateStepFx(double Now)
{
	if (!bStepFxOn)
	{
		return;
	}
	UCameraComponent* Cam = StepFxCamera.Get();
	if (!Cam || Now >= StepFxEnd)
	{
		EndStepFx();
		return;
	}
	const float T = float((Now - StepFxStart) / FMath::Max(StepFxEnd - StepFxStart, 0.01));
	// 확 들어갔다가 서서히 빠진다: 앞 15%에서 최대, 그 뒤로 줄어듦
	const float Amount = T < 0.15f ? T / 0.15f : 1.f - FMath::Square((T - 0.15f) / 0.85f);

	// 시야각은 줄여서(음수) 보스 쪽으로 확 당겨지는 느낌을 준다
	Cam->SetFieldOfView(BaseFov + Tune(TEXT("STEP_FOV_PUNCH"), -8.f) * Amount);

	// 카메라 흔들림: 시작과 파고든 순간(ShakeKickAt)에 각각 1에서 시작해 제곱으로 가라앉는다
	const double ShakeSec = FMath::Max(Tune(TEXT("STEP_SHAKE_SECONDS"), 0.5f), 0.05f);
	const float E1 = FMath::Square(FMath::Clamp(1.f - float((Now - StepFxStart) / ShakeSec), 0.f, 1.f));
	const float E2 = ShakeKickAt > 0.0 ? FMath::Square(FMath::Clamp(1.f - float((Now - ShakeKickAt) / ShakeSec), 0.f, 1.f)) : 0.f;
	const float Env = FMath::Max(E1, E2);
	const float RotAmp = Tune(TEXT("STEP_SHAKE_ROT"), 1.2f) * Env;
	const float LocAmp = Tune(TEXT("STEP_SHAKE_LOC"), 2.5f) * Env;
	const float Tm = float(Now) * 31.f;
	// 카메라는 스프링암 자식이라 상대 위치·회전을 바꿔도 매 프레임 스프링암이 덮어쓴다.
	// 엔진이 스프링암 계산 뒤에 얹어 주는 추가 오프셋(AddAdditiveOffset)으로 흔든다
	const FVector ShakeLoc = FVector(FMath::PerlinNoise1D(Tm + 1.7f), FMath::PerlinNoise1D(Tm + 20.3f), FMath::PerlinNoise1D(Tm + 41.9f)) * LocAmp;
	const FRotator ShakeRot(FMath::PerlinNoise1D(Tm + 63.1f) * RotAmp, FMath::PerlinNoise1D(Tm + 84.7f) * RotAmp, FMath::PerlinNoise1D(Tm + 105.3f) * RotAmp * 1.5f);
	PendingShake = FTransform(ShakeRot, ShakeLoc);   // 실제로 거는 건 ApplyCameraAdditive (줌과 합쳐서)
	Cam->PostProcessSettings.bOverride_VignetteIntensity = true;
	Cam->PostProcessSettings.VignetteIntensity = FMath::Lerp(PrevVignette, Tune(TEXT("STEP_VIGNETTE"), 1.6f), Amount);
	Cam->PostProcessSettings.bOverride_MotionBlurAmount = true;
	Cam->PostProcessSettings.MotionBlurAmount = FMath::Lerp(PrevBlur, 1.f, Amount);
}

void UPerfectDodgeSubsystem::StartBreakZoom(UCameraComponent* Cam)
{
	if (!Cam)
	{
		return;
	}
	BreakZoomCam = Cam;
	bBreakZoom = true;
	BreakZoomStart = FPlatformTime::Seconds();
	// 갑옷 파괴 소리: 깨지는 금속 + 번쩍임은 바로, 저음 임팩트는 줌이 풀릴 때 (멈춤 구간은 일부러 비워 둔다)
	URivenSoundSubsystem::Play(this, TEXT("ArmorBreakMetal"));
	URivenSoundSubsystem::Play(this, TEXT("ArmorFlash"));
	URivenSoundSubsystem::Play(this, TEXT("ArmorBreakImpact"), 1.f, 0.04f + FMath::Max(UTableValueLibrary::GetTuning(TEXT("BREAK_ZOOM_HOLD_SECONDS"), 0.25f), 0.f));
}

void UPerfectDodgeSubsystem::ApplyCameraAdditive(double Now)
{
	// 갑옷 파괴 줌: 빠르게 들어가고(0.04초), 유지(실제 시간), 서서히 빠진다
	float ZoomFov = 0.f;
	UCameraComponent* ZoomCam = BreakZoomCam.Get();
	if (bBreakZoom)
	{
		const float In = 0.04f;
		const float Hold = FMath::Max(UTableValueLibrary::GetTuning(TEXT("BREAK_ZOOM_HOLD_SECONDS"), 0.25f), 0.f);
		const float Out = FMath::Max(UTableValueLibrary::GetTuning(TEXT("BREAK_ZOOM_OUT_SECONDS"), 0.2f), 0.01f);
		const float T = float(Now - BreakZoomStart);
		float Env = 0.f;
		if (T < In) { Env = T / In; }
		else if (T < In + Hold) { Env = 1.f; }
		else if (T < In + Hold + Out) { Env = 1.f - (T - In - Hold) / Out; }
		else { bBreakZoom = false; }
		if (bBreakZoom && ZoomCam)
		{
			// 블루프린트가 이미 시야각을 좁혀 놨으면 그만큼은 빼서 겹치지 않게 한다
			const float Target = UTableValueLibrary::GetTuning(TEXT("BREAK_FOV_PUNCH_ANGLE"), 60.f);
			ZoomFov = Env * FMath::Min(0.f, Target - ZoomCam->FieldOfView);
		}
	}

	UCameraComponent* Cam = ZoomCam ? ZoomCam : StepFxCamera.Get();
	if (bBreakZoom || bStepFxOn)
	{
		if (Cam)
		{
			Cam->ClearAdditiveOffset();   // AddAdditiveOffset은 누적되므로 매 프레임 비우고 한 번만 얹는다
			Cam->AddAdditiveOffset(bStepFxOn ? PendingShake : FTransform::Identity, ZoomFov);
			AdditiveCam = Cam;
		}
	}
	else if (UCameraComponent* Old = AdditiveCam.Get())
	{
		Old->ClearAdditiveOffset();
		AdditiveCam = nullptr;
	}
}

void UPerfectDodgeSubsystem::EndStepFx()
{
	if (!bStepFxOn)
	{
		return;
	}
	bStepFxOn = false;
	if (UCameraComponent* Cam = StepFxCamera.Get())
	{
		Cam->SetFieldOfView(BaseFov);
		PendingShake = FTransform::Identity;
		Cam->PostProcessSettings.bOverride_VignetteIntensity = bPrevVignetteOverride;
		Cam->PostProcessSettings.VignetteIntensity = PrevVignette;
		Cam->PostProcessSettings.bOverride_MotionBlurAmount = bPrevBlurOverride;
		Cam->PostProcessSettings.MotionBlurAmount = PrevBlur;
	}
	StepFxCamera = nullptr;
}

// ---------------- 표시 ----------------

void UPerfectDodgeSubsystem::ShowLabel(const FVector& Location, const FString& Text, const FLinearColor& Color, const FLinearColor& Outline) const
{
	if (UDamageFloaterSubsystem* Floater = GetWorld() ? GetWorld()->GetSubsystem<UDamageFloaterSubsystem>() : nullptr)
	{
		Floater->ShowLabel(Location, Text, Color, Outline);
	}
}

void UPerfectDodgeSubsystem::DebugLine(const FString& Msg, const FColor& Color) const
{
	UE_LOG(LogTemp, Log, TEXT("%s"), *Msg);
	if (GEngine && Tune(TEXT("DEBUG"), 1.f) > 0.5f)
	{
		GEngine->AddOnScreenDebugMessage(-1, 3.f, Color, Msg);
	}
}

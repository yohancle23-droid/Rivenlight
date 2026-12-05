#include "PerfectDodgeSubsystem.h"

#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"
#include "Camera/CameraComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "DamageFloaterSubsystem.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Character.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/WorldSettings.h"
#include "HAL/PlatformTime.h"
#include "Kismet/GameplayStatics.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "TableValueLibrary.h"

namespace PerfectDodge
{
	// 이 글자가 클래스 이름에 있으면 보스
	const TCHAR* BossClassKeyword = TEXT("TalisRibbon");

	// 판정 대상 타격. 몽타주 이름에 Keyword가 들어 있으면 그 공격. 기본 구간 = 몽타주의 ANS_TraceWindow (2026-12-06 에디터에서 읽음)
	struct FHitDef
	{
		const TCHAR* Keyword;
		const TCHAR* Row;      // 표 줄 이름 가운데 부분
		float Start;
		float End;
	};
	const FHitDef Hits[] = {
		{ TEXT("NormalAttack"), TEXT("NORMAL_HIT1"), 0.597f, 0.902f },
		{ TEXT("NormalAttack"), TEXT("NORMAL_HIT2"), 2.231f, 2.510f },
		{ TEXT("DashAttack"),   TEXT("DASH_HIT1"),   0.709f, 0.866f },
	};
	constexpr int32 NumHits = UE_ARRAY_COUNT(Hits);

	// 몸을 빛나게 덧씌우는 재질 = 대시 잔상 재질 재사용 (Color, Opacity 파라미터)
	const TCHAR* GlowMaterialPath = TEXT("/Game/Characters/PlayerAnims/FX/M_DashAfterimage.M_DashAfterimage");
	const FName ColorParam(TEXT("Color"));
	const FName OpacityParam(TEXT("Opacity"));
	const FLinearColor TelegraphColor(4.f, 0.12f, 0.05f, 1.f);

	// 이보다 빠르면 대시가 아니라 순간이동(부활 등)으로 본다
	constexpr float TeleportSpeed = 20000.f;

	// 흑백이 들어가고 빠지는 시간 (실제 초)
	constexpr float GrayInSeconds = 0.06f;
	constexpr float GrayOutSeconds = 0.3f;

	float Tune(const TCHAR* Suffix, float Default)
	{
		return UTableValueLibrary::GetTuning(FName(*(FString(TEXT("PERFECT_DODGE_")) + Suffix)), Default);
	}

	bool MontageMatches(const UAnimMontage* M, int32 HitIndex)
	{
		return M && M->GetName().Contains(Hits[HitIndex].Keyword);
	}
}

using namespace PerfectDodge;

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
	EndGlow();
	EndPlayerGlow();
	EndStepFx();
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

bool UPerfectDodgeSubsystem::GetBossAttack(ACharacter* InBoss, UAnimMontage*& OutMontage, float& OutPos) const
{
	const USkeletalMeshComponent* Mesh = InBoss ? InBoss->GetMesh() : nullptr;
	UAnimInstance* Anim = Mesh ? Mesh->GetAnimInstance() : nullptr;
	UAnimMontage* M = Anim ? Anim->GetCurrentActiveMontage() : nullptr;
	if (!M)
	{
		return false;
	}
	for (int32 i = 0; i < NumHits; ++i)
	{
		if (MontageMatches(M, i))
		{
			OutMontage = M;
			OutPos = Anim->Montage_GetPosition(M);
			return true;
		}
	}
	return false;
}

bool UPerfectDodgeSubsystem::GetHitWindow(int32 HitIndex, float& OutStart, float& OutEnd) const
{
	const FString Row(Hits[HitIndex].Row);
	OutStart = Tune(*(Row + TEXT("_START")), Hits[HitIndex].Start);
	OutEnd = Tune(*(Row + TEXT("_END")), Hits[HitIndex].End);
	return OutStart >= 0.f && OutEnd > OutStart;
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

	UpdateTelegraph(B, Now);
	UpdateStep(Now);
	UpdateStepFx(Now);
	if (Player)
	{
		UpdateDashDetect(Player, B, DeltaTime, Now);
	}
	UpdateEffects(B, Now);
}

// ---------------- 전조 ----------------

void UPerfectDodgeSubsystem::PickTelegraphHit(UAnimMontage* Montage)
{
	// 이 공격의 타마다 확률을 굴리고, 당첨된 타가 여럿이면 그중 하나만 고른다 (한 공격에 전조는 최대 1타)
	const float Chance = Tune(TEXT("TELEGRAPH_CHANCE"), 15.f);
	TArray<int32> Won;
	for (int32 i = 0; i < NumHits; ++i)
	{
		if (MontageMatches(Montage, i) && FMath::FRandRange(0.f, 100.f) < Chance)
		{
			Won.Add(i);
		}
	}
	TeleChosenHit = Won.Num() > 0 ? Won[FMath::RandRange(0, Won.Num() - 1)] : -1;
	bTeleShown = false;
	DebugLine(TeleChosenHit >= 0
		? FString::Printf(TEXT("[극한회피] 전조 당첨: %s"), Hits[TeleChosenHit].Row)
		: FString::Printf(TEXT("[극한회피] 이번 공격 전조 없음 (%s)"), *Montage->GetName()), FColor::Silver);
}

void UPerfectDodgeSubsystem::UpdateTelegraph(ACharacter* InBoss, double Now)
{
	UAnimMontage* M = nullptr;
	float Pos = 0.f;
	if (InBoss && GetBossAttack(InBoss, M, Pos))
	{
		// 새 공격이 시작됐거나 처음부터 다시 틀면 이번 공격의 전조 타를 새로 뽑는다
		if (M != TeleMontage.Get() || Pos < TeleLastPos)
		{
			PickTelegraphHit(M);
		}

		if (TeleChosenHit >= 0 && !bTeleShown)
		{
			float S, E;
			if (GetHitWindow(TeleChosenHit, S, E))
			{
				const float T = FMath::Max(0.f, S - Tune(TEXT("TELEGRAPH_LEAD"), 0.35f));
				if (Pos >= T && Pos < S)
				{
					StartTelegraph(InBoss, Now);
					bTeleShown = true;
				}
			}
		}
		TeleMontage = M;
		TeleLastPos = Pos;
	}
	else
	{
		TeleMontage = nullptr;
		TeleLastPos = -1.f;
		TeleChosenHit = -1;
	}

	// 몸 빛: 확 켜졌다가 서서히 꺼진다
	if (bGlowOn)
	{
		if (Now >= GlowEnd || !GlowMesh.IsValid() || !GlowMid)
		{
			EndGlow();
		}
		else
		{
			const float T = float((Now - GlowStart) / FMath::Max(GlowEnd - GlowStart, 0.01));
			GlowMid->SetScalarParameterValue(OpacityParam, Tune(TEXT("TELEGRAPH_OPACITY"), 0.7f) * (1.f - T * T));
		}
	}
}

void UPerfectDodgeSubsystem::StartTelegraph(ACharacter* InBoss, double Now)
{
	const float Seconds = Tune(TEXT("TELEGRAPH_SECONDS"), 0.45f);

	// 1) 몸 전체를 붉게 빛나게 (원래 덧씌운 재질이 있으면 기억했다가 되돌린다)
	EnsureGlowMaterial();
	USkeletalMeshComponent* Mesh = InBoss->GetMesh();
	if (Mesh && GlowMid)
	{
		if (!bGlowOn)
		{
			PrevOverlay = Mesh->GetOverlayMaterial();
		}
		GlowMid->SetVectorParameterValue(ColorParam, TelegraphColor);
		GlowMid->SetScalarParameterValue(OpacityParam, Tune(TEXT("TELEGRAPH_OPACITY"), 0.7f));
		Mesh->SetOverlayMaterial(GlowMid);
		GlowMesh = Mesh;
		bGlowOn = true;
		GlowStart = Now;
		GlowEnd = Now + Seconds;
	}

	// 2) 공격 지점(머리 높이)에 십자 섬광
	FVector At = InBoss->GetActorLocation() + FVector(0.f, 0.f, 60.f);
	if (Mesh && Mesh->DoesSocketExist(TEXT("head")))
	{
		At = Mesh->GetSocketLocation(TEXT("head"));
	}
	if (UDamageFloaterSubsystem* Floater = GetWorld() ? GetWorld()->GetSubsystem<UDamageFloaterSubsystem>() : nullptr)
	{
		Floater->ShowCrossFlare(At, FLinearColor(1.f, 0.08f, 0.04f, 1.f), Seconds);
	}
}

bool UPerfectDodgeSubsystem::EnsureGlowMaterial()
{
	if (!bTriedLoadGlow)
	{
		bTriedLoadGlow = true;
		GlowMaterial = LoadObject<UMaterialInterface>(nullptr, GlowMaterialPath);
		if (GlowMaterial)
		{
			GlowMid = UMaterialInstanceDynamic::Create(GlowMaterial, this);
			PlayerGlowMid = UMaterialInstanceDynamic::Create(GlowMaterial, this);
		}
		else
		{
			UE_LOG(LogTemp, Warning, TEXT("[극한회피] 빛 재질을 못 찾음: %s"), GlowMaterialPath);
		}
	}
	return GlowMaterial != nullptr;
}

void UPerfectDodgeSubsystem::BeginPlayerGlow(ACharacter* Player, double Now, float Seconds)
{
	USkeletalMeshComponent* Mesh = Player ? Player->GetMesh() : nullptr;
	if (!Mesh || !EnsureGlowMaterial() || !PlayerGlowMid)
	{
		return;
	}
	if (!bPlayerGlowOn)
	{
		PlayerPrevOverlay = Mesh->GetOverlayMaterial();
	}
	PlayerGlowMid->SetVectorParameterValue(ColorParam, FLinearColor(0.6f, 1.6f, 4.f, 1.f));
	PlayerGlowMid->SetScalarParameterValue(OpacityParam, Tune(TEXT("PLAYER_GLOW_OPACITY"), 0.75f));
	Mesh->SetOverlayMaterial(PlayerGlowMid);
	PlayerGlowMesh = Mesh;
	bPlayerGlowOn = true;
	PlayerGlowStart = Now;
	PlayerGlowEnd = Now + Seconds;
}

void UPerfectDodgeSubsystem::EndPlayerGlow()
{
	if (!bPlayerGlowOn)
	{
		return;
	}
	bPlayerGlowOn = false;
	if (UMeshComponent* Mesh = PlayerGlowMesh.Get())
	{
		Mesh->SetOverlayMaterial(PlayerPrevOverlay.Get());
	}
	PlayerGlowMesh = nullptr;
	PlayerPrevOverlay = nullptr;
}

void UPerfectDodgeSubsystem::EndGlow()
{
	if (!bGlowOn)
	{
		return;
	}
	bGlowOn = false;
	if (UMeshComponent* Mesh = GlowMesh.Get())
	{
		Mesh->SetOverlayMaterial(PrevOverlay.Get());
	}
	GlowMesh = nullptr;
	PrevOverlay = nullptr;
}

// ---------------- 판정 ----------------

void UPerfectDodgeSubsystem::UpdateDashDetect(ACharacter* Player, ACharacter* InBoss, float DeltaTime, double Now)
{
	const FVector Loc = Player->GetActorLocation();
	// 플레이어가 실제로 움직인 시간 = 세상 시간 x 플레이어 개인 배율
	const float Dt = DeltaTime * FMath::Max(Player->CustomTimeDilation, 0.01f);
	if (bHasLastLoc && Dt > KINDA_SMALL_NUMBER)
	{
		const float Speed = FVector::Dist2D(Loc, LastPlayerLoc) / Dt;
		const bool bFast = Speed >= Tune(TEXT("DASH_SPEED"), 1200.f) && Speed < TeleportSpeed;
		// 그림자 밟기로 파고드는 움직임은 대시로 치지 않는다
		if (bFast && !bPlayerDashing && !bStepping)
		{
			OnDashStart(Player, InBoss, Now);
		}
		bPlayerDashing = bFast;
	}
	LastPlayerLoc = Loc;
	bHasLastLoc = true;
}

void UPerfectDodgeSubsystem::OnDashStart(ACharacter* Player, ACharacter* InBoss, double Now)
{
	if (bInvulnerable || !InBoss)
	{
		return;
	}

	UAnimMontage* M = nullptr;
	float Pos = 0.f;
	if (!GetBossAttack(InBoss, M, Pos))
	{
		return; // 보스가 판정 대상 공격 중이 아니면 그냥 대시
	}

	const float Dist = FVector::Dist2D(Player->GetActorLocation(), InBoss->GetActorLocation());
	const float Range = Tune(TEXT("RANGE"), 500.f);
	const float Pre = Tune(TEXT("PRE"), 0.3f);
	const float Post = Tune(TEXT("POST"), 0.15f);

	for (int32 i = 0; i < NumHits; ++i)
	{
		float S, E;
		if (!MontageMatches(M, i) || !GetHitWindow(i, S, E) || Pos < S - Pre || Pos > S + Post)
		{
			continue;
		}
		if (i != TeleChosenHit)
		{
			DebugLine(FString::Printf(TEXT("[극한회피] 일반 대시: %s 는 전조 없는 타"), Hits[i].Row), FColor::Silver);
		}
		else if (Dist > Range)
		{
			DebugLine(FString::Printf(TEXT("[극한회피] 실패: 멀다  거리 %.0f > %.0f"), Dist, Range), FColor::Orange);
		}
		else
		{
			DebugLine(FString::Printf(TEXT("[극한회피] 성공  %s  몽타주 %.2f초 (구간 %.2f~%.2f)  거리 %.0f"),
				Hits[i].Row, Pos, S - Pre, S + Post, Dist), FColor::Cyan);
			BeginPerfectDodge(Player, M, E, Now);
		}
		return;
	}
	if (TeleChosenHit >= 0)
	{
		DebugLine(FString::Printf(TEXT("[극한회피] 실패: 타이밍  몽타주 %.2f초  거리 %.0f"), Pos, Dist), FColor::Orange);
	}
}

void UPerfectDodgeSubsystem::BeginPerfectDodge(ACharacter* Player, UAnimMontage* Montage, float HitEnd, double Now)
{
	UWorld* World = GetWorld();

	// 무적: 이 타격이 끝날 때까지
	bInvulnerable = true;
	InvulnPlayer = Player;
	bPrevCanBeDamaged = Player->CanBeDamaged();
	Player->SetCanBeDamaged(false);
	InvulnMontage = Montage;
	InvulnEndPos = HitEnd + 0.1f;
	InvulnCapSeconds = Now + Tune(TEXT("INVULN_MAX_SECONDS"), 3.f);

	// 세상 느리게, 플레이어는 제 속도
	SlowScale = FMath::Clamp(Tune(TEXT("SLOW_SCALE"), 0.25f), 0.05f, 1.f);
	const float SlowSeconds = Tune(TEXT("SLOW_SECONDS"), 0.8f);
	SlowEnd = Now + SlowSeconds;
	UGameplayStatics::SetGlobalTimeDilation(World, SlowScale);
	Player->CustomTimeDilation = Tune(TEXT("PLAYER_RATE"), 1.f) / SlowScale;
	SlowPlayer = Player;
	bSlowOn = true;

	BeginGray(Player, Now, SlowSeconds);

	ShowLabel(Player->GetActorLocation() + FVector(0.f, 0.f, 120.f), TEXT("극한 회피"), FLinearColor(0.75f, 0.9f, 1.f, 1.f));

	// 극한 회피 연출: 몸이 푸르게 빛나고, 피한 자리에 푸른 고리가 퍼지고, 푸른 빛줄기가 번쩍
	BeginPlayerGlow(Player, Now, SlowSeconds);
	if (UDamageFloaterSubsystem* Floater = World ? World->GetSubsystem<UDamageFloaterSubsystem>() : nullptr)
	{
		const FVector Feet = Player->GetActorLocation() - FVector(0.f, 0.f, Player->GetSimpleCollisionHalfHeight());
		Floater->ShowRing(Feet, FLinearColor(0.35f, 0.75f, 1.f, 1.f), 0.6f);
		Floater->ShowCrossFlare(Player->GetActorLocation(), FLinearColor(0.3f, 0.7f, 1.f, 1.f), 0.3f);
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
		GrayStart = Now;
	}
	GrayCamera = Cam;
	bGrayOn = true;
	GrayEnd = FMath::Max(GrayEnd, Now + Seconds);
}

// ---------------- 효과 유지/해제 ----------------

void UPerfectDodgeSubsystem::UpdateEffects(ACharacter* InBoss, double Now)
{
	// 무적: 같은 공격의 타격 구간이 끝나면 해제
	if (bInvulnerable)
	{
		UAnimMontage* M = nullptr;
		float Pos = 0.f;
		const bool bSameAttack = InBoss && GetBossAttack(InBoss, M, Pos) && M == InvulnMontage.Get();
		if (!bSameAttack || Pos > InvulnEndPos || Now > InvulnCapSeconds)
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

	// 플레이어 몸 빛: 서서히 꺼진다
	if (bPlayerGlowOn)
	{
		if (Now >= PlayerGlowEnd || !PlayerGlowMesh.IsValid() || !PlayerGlowMid)
		{
			EndPlayerGlow();
		}
		else
		{
			const float T = float((Now - PlayerGlowStart) / FMath::Max(PlayerGlowEnd - PlayerGlowStart, 0.01));
			PlayerGlowMid->SetScalarParameterValue(OpacityParam, Tune(TEXT("PLAYER_GLOW_OPACITY"), 0.75f) * (1.f - T * T));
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
	InvulnPlayer = nullptr;
	InvulnMontage = nullptr;
}

void UPerfectDodgeSubsystem::EndSlow()
{
	if (!bSlowOn)
	{
		return;
	}
	bSlowOn = false;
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

	const float StepFxSeconds = Tune(TEXT("STEP_GRAY_SECONDS"), 0.6f);
	BeginGray(Player, Now, StepFxSeconds);
	BeginStepFx(Player, Now, StepFxSeconds);
	ShowLabel(Player->GetActorLocation() + FVector(0.f, 0.f, 120.f), TEXT("그림자 밟기"), FLinearColor(0.7f, 0.45f, 1.f, 1.f));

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
		// 다 파고든 순간 보스 몸에 흰 섬광
		if (ACharacter* B = Boss.Get())
		{
			if (UDamageFloaterSubsystem* Floater = GetWorld() ? GetWorld()->GetSubsystem<UDamageFloaterSubsystem>() : nullptr)
			{
				Floater->ShowCrossFlare(B->GetActorLocation() + FVector(0.f, 0.f, 40.f), FLinearColor(1.f, 0.95f, 0.85f, 1.f), 0.3f);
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
		bPrevVignetteOverride = Cam->PostProcessSettings.bOverride_VignetteIntensity;
		PrevVignette = Cam->PostProcessSettings.VignetteIntensity;
	}
	StepFxCamera = Cam;
	bStepFxOn = true;
	StepFxStart = Now;
	StepFxEnd = Now + Seconds;

	// 화면 바깥에서 가운데로 몰리는 흰 속도선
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

	Cam->SetFieldOfView(BaseFov + Tune(TEXT("STEP_FOV_PUNCH"), 12.f) * Amount);
	Cam->PostProcessSettings.bOverride_VignetteIntensity = true;
	Cam->PostProcessSettings.VignetteIntensity = FMath::Lerp(PrevVignette, Tune(TEXT("STEP_VIGNETTE"), 1.6f), Amount);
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
		Cam->PostProcessSettings.bOverride_VignetteIntensity = bPrevVignetteOverride;
		Cam->PostProcessSettings.VignetteIntensity = PrevVignette;
	}
	StepFxCamera = nullptr;
}

// ---------------- 표시 ----------------

void UPerfectDodgeSubsystem::ShowLabel(const FVector& Location, const FString& Text, const FLinearColor& Color) const
{
	if (UDamageFloaterSubsystem* Floater = GetWorld() ? GetWorld()->GetSubsystem<UDamageFloaterSubsystem>() : nullptr)
	{
		Floater->ShowLabel(Location, Text, Color);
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

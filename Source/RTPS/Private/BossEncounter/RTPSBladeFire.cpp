#include "BossEncounter/RTPSBladeComponent.h"
#include "Animation/AnimInstance.h"
#include "Animation/AnimSequence.h"
#include "Animation/AnimMontage.h"
#include "BossEncounter/RTPSBladeEmbers.h"
#include "BossEncounter/RTPSBossEncounter.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/World.h"
#include "Game/RTPSRuntimeTest.h"
#include "Grass/RTPSGrassCut.h"
#include "Grass/RTPSVegetationGridSubsystem.h"
#include "Kismet/GameplayStatics.h"
#include "Sound/SoundBase.h"

void URTPSBladeComponent::Telegraph(ERTPSStrike Type,float Seconds)
{
    EndTelegraph();
    if (!bHeavy || Seconds<=0 || bAttacking) return;
    auto* Anim=CastChecked<ARTPSAshKnight>(GetOwner())->GetMesh()->GetAnimInstance();
    // Use the anticipation pose only, never a live hit window during tracking.
    using E=ERTPSStrike;
    UAnimSequence* Prep=RTPSStrike::Get(Type).bSlam ? Moves.FindRef(E::Smash).Get() :
        Type==E::KnightSpin ? Moves.FindRef(E::Spin).Get() : PrimaryClip.Get();
    if (Anim && Prep)
        Tell=Anim->PlaySlotAnimationAsDynamicMontage(Prep,TEXT("DefaultSlot"),.09f,.09f,
            (Type==E::KnightSpin ? .18f : .31f)/Seconds);
    if (DrawSound) UGameplayStatics::PlaySoundAtLocation(this,DrawSound,GetComponentLocation(),.67f,
        FMath::Clamp(.4f/Seconds,.68f,1.25f));
}

void URTPSBladeComponent::EndTelegraph()
{
    if (!Tell) return;
    if (auto* Anim=CastChecked<ARTPSAshKnight>(GetOwner())->GetMesh()->GetAnimInstance())
        Anim->Montage_Stop(.10f,Tell);
    Tell=nullptr;
}

void URTPSBladeComponent::SetFlaming(bool bEnabled)
{
    if (!bHeavy || bFlaming==bEnabled) return;
    bFlaming=bEnabled;
    auto* Mesh=CastChecked<ARTPSAshKnight>(GetOwner())->GetMesh();
    if (!bEnabled)
    {
        Mesh->SetOverlayMaterial(nullptr);
        if (Embers) { Embers->DestroyComponent(); Embers=nullptr; }
        return;
    }
    ++Activations;
    Mesh->SetOverlayMaterial(Fissures);
    Embers=NewObject<URTPSBladeEmbers>(GetOwner());
    Embers->SetupAttachment(this);
    Embers->RegisterComponent();
    Embers->Ignite(EmberMaterial,Guard,Length,HalfWidth);
}

void URTPSBladeComponent::BeginTrace()
{
    HeatCells.Reset();
    Ignitions=BurningPieces=Scrapes=0;
    FirstRoot=PressurePoint=PressureDirection=LastTip=FVector::ZeroVector;
}

bool URTPSBladeComponent::GroundAt(FVector Point,FVector& Surface) const
{
    FHitResult Hit;
    FCollisionQueryParams Params(SCENE_QUERY_STAT(BladeGround),false,GetOwner());
    if (!GetWorld()->LineTraceSingleByObjectType(Hit, Point+FVector(0,0,90), Point-FVector(0,0,320),
        FCollisionObjectQueryParams(ECC_WorldStatic),Params) || Hit.ImpactNormal.Z<.58) return false;
    Surface=Hit.ImpactPoint;
    return true;
}

FRotator URTPSBladeComponent::DragRotation(FVector Direction,float Pull) const
{
    // Fit the trailing edge to the terrain, with the actual scaled hand height.
    const double Reach=Length*GetComponentTransform().GetScale3D().X;
    const FVector Grip=GetComponentLocation();
    double Angle=52;
    FVector Ground;
    for (int I=0; I<2; ++I)
    {
        const FVector Behind=Grip-Direction*(Reach*FMath::Cos(FMath::DegreesToRadians(Angle)));
        if (!GroundAt(Behind,Ground)) break;
        Angle=FMath::RadiansToDegrees(FMath::Asin(FMath::Clamp((Grip.Z-Ground.Z-1.5)/Reach,0.,1.)));
    }
    return FRotator(-Angle*(1-Pull),Direction.Rotation().Yaw+180*(1-Pull),0);
}

void URTPSBladeComponent::Heat(FVector Position,bool bGround)
{
    auto* State=GetWorld()->GetGameState<ARTPSBossGameState>();
    if (!bFlaming || !bAttacking || !State || State->BossPhase!=2 || State->bTransitioning ||
        State->Result!=ERTPSDuelResult::Fighting) return;
    auto* Grid=GetWorld()->GetSubsystem<URTPSVegetationGridSubsystem>();
    const FIntPoint Key=Grid->CellCoordinates(Position);
    if (HeatCells.Contains(Key)) return;
    // A ledge above grass must not set the vegetation below it alight.
    if (bGround)
    {
        const auto Map=Grid->GetGrassMapSample(Position);
        if (Map.Type!=ERTPSGrassType::None && FMath::Abs(Map.GroundZ-Position.Z)>38) return;
    }
    HeatCells.Add(Key);
    const bool bLit=Grid->TryIgniteCell(Position);
    Ignitions+=bLit;
    if (!RTPSRuntimeTest::Directory().IsEmpty())
        RTPSRuntimeTest::Emit(TEXT("blade_heat"),{{TEXT("attempt_id"),State->AttemptId.ToString()},
            {TEXT("attack_id"),LexToString(AttackId)},{TEXT("sample"),LexToString(Samples)},
            {TEXT("cell"),Key.ToString()},{TEXT("position"),Position.ToString()},
            {TEXT("source"),bGround?TEXT("ground"):TEXT("leaf")},{TEXT("ignited"),LexToString(bLit)}});
}

void URTPSBladeComponent::SweepTip(const FRTPSBladePath& Tip)
{
    if (Embers) Embers->Trail(Tip.Start,Tip.End,GetComponentLocation());
    // Sample just this sweep. No previous ground point is carried over a gap.
    const FVector Travel=Tip.End-Tip.Start;
    const int32 Steps=FMath::Max(1,FMath::CeilToInt(Travel.Size()/9.));
    int32 Touches=0;
    for (int32 I=1;I<=Steps;++I)
    {
        const FVector P=Tip.Start+Travel*(double(I)/Steps);
        FVector Ground;
        if (!GroundAt(P,Ground) || FMath::Abs(P.Z-Ground.Z)>Tip.Radius) continue;
        ++Touches;
        Heat(Ground,true);
        if (!Scrapes || FVector::DistSquared(Ground,LastSpark)>=FMath::Square(22.))
        {
            LastSpark=Ground;
            ++Scrapes;
            if (Embers) Embers->Spark(Ground,Travel.GetSafeNormal2D());
            if (!RTPSRuntimeTest::Directory().IsEmpty())
                RTPSRuntimeTest::Emit(TEXT("blade_spark"),{{TEXT("attack_id"),LexToString(AttackId)},
                    {TEXT("sample"),LexToString(Samples)},{TEXT("position"),Ground.ToString()},
                    {TEXT("gap_cm"),LexToString(P.Z-Ground.Z)},{TEXT("radius_cm"),LexToString(Tip.Radius)}});
        }
    }
    if (!RTPSRuntimeTest::Directory().IsEmpty() && Strike==ERTPSStrike::DragRush)
        RTPSRuntimeTest::Emit(TEXT("drag_tip"),{{TEXT("attack_id"),LexToString(AttackId)},
            {TEXT("sample"),LexToString(Samples)},{TEXT("time"),LexToString(LastPosition)},
            {TEXT("ground_points"),LexToString(Touches)},{TEXT("end"),Tip.End.ToString()}});
}

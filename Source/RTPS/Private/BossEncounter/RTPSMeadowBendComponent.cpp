#include "BossEncounter/RTPSMeadowBendComponent.h"

#include "BossEncounter/RTPSBossEncounter.h"
#include "CanvasItem.h"
#include "Engine/Canvas.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GlobalRenderResources.h"
#include "Grass/RTPSVegetationGridSubsystem.h"
#include "Kismet/KismetRenderingLibrary.h"

namespace
{
    // L_BossMeadow occupies the central 164 m. One texel represents 16 cm.
    constexpr float MeadowSpan = 16384.f;
    constexpr int32 BendResolution = 1024;
    constexpr int32 DiscSides = 16;
}

URTPSMeadowBendComponent::URTPSMeadowBendComponent()
{
    PrimaryComponentTick.bCanEverTick = true;
    PrimaryComponentTick.TickGroup = TG_PostPhysics;
}

void URTPSMeadowBendComponent::BeginPlay()
{
    Super::BeginPlay();
    Previous = FVector2D(GetOwner()->GetActorLocation());
    auto* Grid = GetWorld()->GetSubsystem<URTPSVegetationGridSubsystem>();
    if (!Grid || !FApp::CanEverRender()) return;
    Field = UKismetRenderingLibrary::CreateRenderTarget2D(this, BendResolution, BendResolution,
        RTF_RGBA8, FLinearColor::Transparent);
    if (!Field) return;
    UKismetRenderingLibrary::ClearRenderTarget2D(this, Field, FLinearColor::Transparent);
    Grid->SetBendField(Field, 1.f / MeadowSpan);
}

void URTPSMeadowBendComponent::EndPlay(const EEndPlayReason::Type Reason)
{
    if (Field)
    {
        if (auto* Grid = GetWorld()->GetSubsystem<URTPSVegetationGridSubsystem>()) Grid->SetBendField(nullptr, 0.f);
        Field = nullptr;
    }
    Super::EndPlay(Reason);
}

void URTPSMeadowBendComponent::PushGrass(const FVector& Point, const FVector& Direction, float Radius, float Strength)
{
    // A zero direction produces an outward impulse, as on landing. Weapon traces
    // never move the walking trail origin, even when the knight is the source.
    if (Field && Radius > 0)
        Trail.Add(FContact{FVector2D(Point), FVector2D(Direction).GetSafeNormal(),
            GetWorld()->GetTimeSeconds(), Radius, FMath::Clamp(Strength, 0.f, 1.f)});
}

void URTPSMeadowBendComponent::Land(const FVector& Point)
{
    Previous = FVector2D(Point);
    if (Field) Trail.Add(FContact{Previous, FVector2D::ZeroVector, GetWorld()->GetTimeSeconds(), 125.f, LandingForce});
}

void URTPSMeadowBendComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* Tick)
{
    Super::TickComponent(DeltaTime, TickType, Tick);
    if (!Field) return;
    const auto* Hero = CastChecked<ARTPSHero>(GetOwner());
    const auto* Movement = Hero->GetCharacterMovement();
    const FVector2D Here(Hero->GetActorLocation());
    const FVector2D Delta = Here - Previous;
    const double Distance = Delta.Size();
    const double Now = GetWorld()->GetTimeSeconds();
    // Sample by distance so that frame rate does not set trail density. Ignore teleports.
    if (!Movement->IsMovingOnGround() || Distance > 1500.f * DeltaTime + 32.f)
    {
        Previous = Here;
    }
    else if (Distance >= 12.0)
    {
        const FVector2D Direction = Delta / Distance;
        const float Speed = Movement->Velocity.Size2D();
        const float Force = Hero->bRolling ? RollForce :
            FMath::Lerp(WalkForce, SprintForce, FMath::Clamp((Speed - 330.f) / 320.f, 0.f, 1.f));
        const int32 Steps = FMath::CeilToInt(Distance / 18.0);
        for (int32 Index = 1; Index <= Steps; ++Index)
        {
            const double T = double(Index) / Steps;
            Trail.Add(FContact{Previous + Delta * T, Direction, Now - (1.0 - T) * DeltaTime,
                Hero->bRolling ? 98.f : 70.f, Force});
        }
        Previous = Here;
    }
    if (Trail.IsEmpty()) return;
    Trail.RemoveAll([this, Now](const FContact& Contact) { return Now - Contact.Time >= RecoverySeconds; });
    UKismetRenderingLibrary::ClearRenderTarget2D(this, Field, FLinearColor::Transparent);
    if (!Trail.IsEmpty()) Draw(Now);
}

void URTPSMeadowBendComponent::Draw(double Now)
{
    UCanvas* Canvas = nullptr;
    FVector2D Size;
    FDrawToRenderTargetContext Context;
    UKismetRenderingLibrary::BeginDrawCanvasToRenderTarget(this, Field, Canvas, Size, Context);
    if (!Canvas) return;

    FCanvasTriangleItem Batch(FVector2D::ZeroVector, FVector2D::ZeroVector, FVector2D::ZeroVector, GWhiteTexture);
    Batch.BlendMode = SE_BLEND_Translucent;
    Batch.TriangleList.Reset(Trail.Num() * DiscSides * 3);
    for (const FContact& Contact : Trail)
    {
        const FVector2D Center = (Contact.Point / MeadowSpan + FVector2D(0.5, 0.5)) * Size;
        const float Radius = Contact.Radius * Size.X / MeadowSpan;
        const float Weight = Contact.Force * (1.f - FMath::SmoothStep(0.f, RecoverySeconds, float(Now - Contact.Time)));
        const bool Radial = Contact.Direction.IsZero();
        // Store signed pressure as 2*RG-B. Clearing to black and filtering both give zero at rest.
        auto Color = [&](FVector2D Axis, float Alpha)
        {
            const FVector2D D = Radial ? Axis : Contact.Direction;
            return FLinearColor((D.X + 1) * Weight * .5, (D.Y + 1) * Weight * .5, Weight, Alpha);
        };
        for (int32 Side = 0; Side < DiscSides; ++Side)
        {
            const FVector2D A = FVector2D(1,0).GetRotated(360.f * Side / DiscSides);
            const FVector2D B = FVector2D(1,0).GetRotated(360.f * (Side+1) / DiscSides);
            const FVector2D InnerA = Center + A * (Radius * .45f);
            const FVector2D InnerB = Center + B * (Radius * .45f);
            const FVector2D OuterA = Center + A * Radius;
            const FVector2D OuterB = Center + B * Radius;
            auto Tri = [&](FVector2D P, FVector2D Q, FVector2D R, FLinearColor C, FLinearColor D, FLinearColor E)
            {
                auto& Item = Batch.TriangleList.AddDefaulted_GetRef();
                Item.V0_Pos = P; Item.V1_Pos = Q; Item.V2_Pos = R;
                Item.V0_Color = C; Item.V1_Color = D; Item.V2_Color = E;
                Item.V0_UV = Item.V1_UV = Item.V2_UV = FVector2D::ZeroVector;
            };
            Tri(Center, InnerA, InnerB, Color(FVector2D::ZeroVector,1), Color(A,1), Color(B,1));
            Tri(InnerA, OuterA, InnerB, Color(A,1), Color(A,0), Color(B,1));
            Tri(OuterA, OuterB, InnerB, Color(A,0), Color(B,0), Color(B,1));
        }
    }
    Canvas->DrawItem(Batch);
    UKismetRenderingLibrary::EndDrawCanvasToRenderTarget(this, Context);
}

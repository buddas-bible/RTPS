#if UE_BUILD_DEVELOPMENT
#include "BossEncounter/RTPSBossEncounter.h"
#include "BossEncounter/RTPSCombatAttributes.h"
#include "BossEncounter/RTPSCombatEffects.h"
#include "BossEncounter/RTPSCombatSystem.h"
#include "BossEncounter/RTPSKnightPatterns.h"
#include "BossEncounter/RTPSMeadowBendComponent.h"
#include "Components/BoxComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/World.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Game/RTPSRuntimeTest.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Grass/RTPSGrassCut.h"
#include "Grass/RTPSVegetationGridSubsystem.h"
#include "Kismet/GameplayStatics.h"
#include "Kismet/KismetMaterialLibrary.h"
#include "Kismet/KismetRenderingLibrary.h"
#include "Materials/MaterialParameterCollection.h"
#include "Misc/CommandLine.h"
#include "NiagaraFunctionLibrary.h"
#include "NiagaraParameterCollection.h"
#include "PCGComponent.h"
#include "TimerManager.h"

// Each wind uses a fresh level via the normal duel retry. Only the attack scheduler is
// parked: movement, GAS, floor sweeps, the PCG instances and fire timer are live.
struct FRTPSMeadowFireProbe
{
    FTimerHandle Timer;
    int32 Attempt = 0, Step = 0, ProtectedFrames = 0;
    uint64 Frame = 0;
    double Start = 0, Deadline = 0, EndTime = 0, Burnout = -1, Gap = 0;
    float HeroHP = 0, KnightHP = 0, FinalHP = 0;
    FVector HeroPos, Origin, InitialWind, Strip, Normal, MaskPoint;
    TWeakObjectPtr<UBoxComponent> Platform;
    TWeakObjectPtr<UNiagaraParameterCollectionInstance> Niagara;
    TArray<FString> Checks;
    TSet<TWeakObjectPtr<UPCGComponent>> Sources;
    int32 SavedRoots = 0, NormalRoots = 0;
    bool bBaseline = true;
    bool bMasksChecked = false;

    // Compare actual instances, not cached fuel or rendered coverage. Aggregate across
    // spawners because several density bands can contribute roots to the same cell.
    struct FDensity
    {
        TMap<FIntPoint,int32> Cells;
        int32 Roots = 0, Packed = 0, Invalid = 0;
        float MaxPitch = 0, MaxRoll = 0;
    };
    FDensity Saved;

    FDensity MeasureDensity() const
    {
        FDensity Result;
        for (auto Source : Sources)
        {
            if (!Source.IsValid()) { ++Result.Invalid; continue; }
            for (auto* C : TInlineComponentArray<UInstancedStaticMeshComponent*>(Source->GetOwner()))
            {
                if (!C->IsRegistered() || !URTPSVegetationGridSubsystem::GetGrassMaterial(*C)) continue;
                const int32 Stride = C->NumCustomDataFloats;
                for (int32 I=0; I<C->GetInstanceCount(); ++I)
                {
                    FTransform T;
                    if (!C->GetInstanceTransform(I,T,true)) { ++Result.Invalid; continue; }
                    ++Result.Roots;
                    ++Result.Cells.FindOrAdd(URTPSVegetationGridSubsystem::CellCoordinates(T.GetLocation()));
                    // The two secondary samplers only supply Rand0 and Rand1.
                    if (Stride==2) continue;
                    const int32 Offset = I*Stride;
                    if (Stride!=5 || !C->PerInstanceSMCustomData.IsValidIndex(Offset+4)) { ++Result.Invalid; continue; }
                    const float Pitch = FMath::Abs(C->PerInstanceSMCustomData[Offset+3]);
                    const float Roll = FMath::Abs(C->PerInstanceSMCustomData[Offset+4]);
                    if (C->PerInstanceSMCustomData[Offset+2]!=0 || !FMath::IsFinite(Pitch) ||
                        !FMath::IsFinite(Roll) || Pitch>1 || Roll>1) ++Result.Invalid;
                    Result.MaxPitch = FMath::Max(Result.MaxPitch,Pitch);
                    Result.MaxRoll = FMath::Max(Result.MaxRoll,Roll);
                    ++Result.Packed;
                }
            }
        }
        return Result;
    }

    bool CompareDensity() const
    {
        const auto Fresh = MeasureDensity();
        int32 Changed = 0;
        for (const auto& Pair : Saved.Cells)
            Changed += Fresh.Cells.FindRef(Pair.Key)!=Pair.Value;
        for (const auto& Pair : Fresh.Cells)
            Changed += !Saved.Cells.Contains(Pair.Key);
        RTPSRuntimeTest::Emit(TEXT("fire_density"),{{TEXT("case"),LexToString(Attempt)},
            {TEXT("sources"),LexToString(Sources.Num())},{TEXT("cells"),LexToString(Saved.Cells.Num())},
            {TEXT("saved"),LexToString(Saved.Roots)},{TEXT("fresh"),LexToString(Fresh.Roots)},
            {TEXT("changed_cells"),LexToString(Changed)},{TEXT("packed_roots"),LexToString(Fresh.Packed)},
            {TEXT("invalid_channels"),LexToString(Fresh.Invalid)},
            {TEXT("max_abs_pitch"),LexToString(Fresh.MaxPitch)},{TEXT("max_abs_roll"),LexToString(Fresh.MaxRoll)}});
        return Saved.Roots>0 && Changed==0 && Fresh.Packed>0 && Fresh.Invalid==0;
    }

    // Count physical roots, including any that the fire state texture might already hide.
    int32 CountRoots(URTPSVegetationGridSubsystem& Grid, FVector P, bool bCollect = false, FVector* Closest = nullptr)
    {
        int32 Count = 0;
        const FVector2D XY(P), Half(50,50);
        const FBox2D Area(XY-Half,XY+Half);
        for (auto* Component : Grid.QueryGrassComponents(Area))
        {
            const auto Extent = Component->Bounds.GetBox().ExpandBy(1);
            const FBox Bounds(FVector(Area.Min,Extent.Min.Z),FVector(Area.Max,Extent.Max.Z));
            for (int32 Index : Grid.QueryGrassRoots(*Component,Bounds))
            {
                FTransform Transform;
                if (!Component->GetInstanceTransform(Index,Transform,true) ||
                    Grid.CellCoordinates(P) != Grid.CellCoordinates(Transform.GetLocation())) continue;
                if (Closest && (Count==0 || FVector::DistSquaredXY(P,Transform.GetLocation()) < FVector::DistSquaredXY(P,*Closest)))
                    *Closest = Transform.GetLocation();
                if (bCollect)
                {
                    auto* Source = Component->GetOwner()->FindComponentByClass<UPCGComponent>();
                    if (!Source || !Source->bGenerated) return -1;
                    Sources.Add(Source);
                }
                ++Count;
            }
        }
        return Count;
    }

    void Finish(ARTPSBossGameMode& Mode, const TCHAR* Error)
    {
        auto* State = Mode.GetGameState<ARTPSBossGameState>();
        RTPSRuntimeTest::Emit(TEXT("fire_result"), {
            {TEXT("case"), LexToString(Attempt)}, {TEXT("attempt_id"), State->AttemptId.ToString()},
            {TEXT("result"), Error ? TEXT("FAIL") : TEXT("PASS")}, {TEXT("failedStep"), Error ? Error : TEXT("")},
            {TEXT("checks"), FString::Join(Checks,TEXT(","))}, {TEXT("step"), LexToString(Step)}});
        Mode.GetWorldTimerManager().ClearTimer(Timer);
        if (!Error && Attempt < 3) Mode.Retry();
    }

    void Tick(ARTPSBossGameMode& Mode)
    {
        if (Frame == GFrameCounter) return;
        Frame = GFrameCounter;
        auto* W = Mode.GetWorld();
        auto* Grid = W->GetSubsystem<URTPSVegetationGridSubsystem>();
        auto* State = Mode.GetGameState<ARTPSBossGameState>();
        auto* K = State->AshKnight.Get();
        auto* H = CastChecked<ARTPSHero>(UGameplayStatics::GetPlayerPawn(W,0));
        auto* Move = H->GetCharacterMovement();
        const double Now = W->GetTimeSeconds();
        const double Age = Now - Start;
        const float HP = H->Attributes->GetHealth();
        const float BossHP = K->Attributes->GetHealth();
        const FVector Wind = Attempt == 1 ? FVector::ForwardVector : Attempt == 2 ? FVector::RightVector : FVector::ZeroVector;
        const FVector Heading = Attempt == 2 ? FVector::RightVector : FVector::ForwardVector;
        const FVector X(100,0,0), Y(0,100,0);
        auto Fire = [&](FVector P){ return Grid->FindFireState(Grid->CellCoordinates(P)); };
        auto Burning = [&](FVector P){ return Grid->GetCellAtLocation(P).bBurning; };
        auto CheckMasks = [&](bool bMarked)
        {
            auto* Cut = FindObject<UTextureRenderTarget2D>(nullptr,TEXT("/Game/Materials/RT_GrassCut.RT_GrassCut"));
            if (!Cut || !H->GrassBend->Field) return false;
            const FVector P = MaskPoint;
            const double U = P.X/16384+.5, V = P.Y/16384+.5;
            const float R = UKismetRenderingLibrary::ReadRenderTargetRawUV(W,Cut,U,V,false).R;
            const float B = UKismetRenderingLibrary::ReadRenderTargetRawUV(W,H->GrassBend->Field,U,V,false).B;
            RTPSRuntimeTest::Emit(TEXT("fire_masks"),{{TEXT("case"),LexToString(Attempt)},
                {TEXT("root"),P.ToString()},{TEXT("cut"),LexToString(R)},{TEXT("bend"),LexToString(B)}});
            return bMarked ? R>0 && B>0 : R==0 && B==0;
        };
        auto Place = [&](FVector P)
        {
            Move->StopMovementImmediately();
            H->SetActorLocationAndRotation(P, FRotator::ZeroRotator, false, nullptr, ETeleportType::TeleportPhysics);
            Move->bForceNextFloorCheck = true;
        };
#define B11_REQUIRE(Name, Condition) do { if (!(Condition)) return Finish(Mode,TEXT(Name)); Checks.Add(TEXT(Name)); } while (false)
        if (Now > Deadline) return Finish(Mode,TEXT("timeout"));
        if (Step == 0)
        {
            K->Patterns->Stop(TEXT("controlled_fire_test"));
            HeroPos = H->GetActorLocation();
            Normal = K->GetActorLocation();
            // Respect authored PCG and landscape types. Moisture overrides only classify fallback cells.
            auto HasType = [&](FVector P, ERTPSGrassType Type)
            {
                return Grid->GetGrassMapSample(P).Type == Type && Grid->GetCellAtLocation(P).Fuel > 0;
            };
            auto Dry = [&](FVector P){ return HasType(P, ERTPSGrassType::Dry); };
            auto FindDry = [&](FVector& Out, bool bCross)
            {
                for (int i=0; i<=36; ++i)
                {
                    const int Row = (i%2 ? -1 : 1)*(i/2+1);
                    for (int j=0; j<=36; ++j)
                    {
                        const FVector P = FVector(50,50,Normal.Z) + Row*Y + (j-18)*X;
                        if (FVector::Dist2D(P,Normal)<700 || FVector::Dist2D(P,HeroPos)<700 ||
                            FVector::Dist2D(P,HeroPos+4*X)<700 || (!bCross && FVector::Dist2D(P,Origin)<850)) continue;
                        if (!Dry(P) || !Dry(P+X) || !Dry(P+2*X)) continue;
                        if (bCross && (!Dry(P+Y) || !Dry(P+2*Y) || !Dry(P-X) || !Dry(P-Y))) continue;
                        Out = P;
                        return true;
                    }
                }
                return false;
            };
            B11_REQUIRE("authored_patches", FindDry(Origin,true) && FindDry(Strip,false) &&
                HasType(Normal,ERTPSGrassType::Normal) && Grid->GetCellAtLocation(Normal+Y).Fuel > 0);
            // Check the whole loaded meadow once. Retries use the same two combat tiles.
            SavedRoots = CountRoots(*Grid,Normal,true);
            B11_REQUIRE("pcg_sources", SavedRoots>0 && CountRoots(*Grid,Origin,true)>0 &&
                CountRoots(*Grid,Strip+X,true)>0);
            if (Attempt==1)
            {
                for (auto* C : Grid->QueryGrassComponents(FBox2D(FVector2D(-8192,-8192),FVector2D(8192,8192))))
                    if (auto* Source=C->GetOwner()->FindComponentByClass<UPCGComponent>(); Source && Source->bGenerated)
                        Sources.Add(Source);
            }
            Saved = MeasureDensity();
            for (auto Source : Sources) Source->CleanupLocal(true);
            Step = 8;
            return;
        }
        if (Step == 10)
        {
            NormalRoots = CountRoots(*Grid,Normal);
            RTPSRuntimeTest::Emit(TEXT("fire_baseline"),{{TEXT("case"),LexToString(Attempt)},
                {TEXT("normal_saved"),LexToString(SavedRoots)},{TEXT("normal_fresh"),LexToString(NormalRoots)},
                {TEXT("dry_fresh"),LexToString(CountRoots(*Grid,Origin))},{TEXT("strip_fresh"),LexToString(CountRoots(*Grid,Strip+X))}});
            B11_REQUIRE("pcg_density", CompareDensity() && NormalRoots==SavedRoots);
            B11_REQUIRE("pcg_baseline", NormalRoots>0 && CountRoots(*Grid,Origin)>0);
            K->SetActorLocation(Origin,false,nullptr,ETeleportType::TeleportPhysics);
            K->GetCharacterMovement()->bForceNextFloorCheck = true;
            HeroHP = HP;
            KnightHP = BossHP;
            auto* MPC = LoadObject<UMaterialParameterCollection>(nullptr,TEXT("/Game/Materials/MPC_Wind.MPC_Wind"));
            auto* NPC = LoadObject<UNiagaraParameterCollection>(nullptr,TEXT("/Game/Materials/NPC_Wind.NPC_Wind"));
            B11_REQUIRE("wind_assets", MPC && NPC);
            Niagara = UNiagaraFunctionLibrary::GetNiagaraParameterCollection(W,NPC);
            InitialWind = Grid->GetFireWind();
            B11_REQUIRE("clean_world", !Fire(Origin) && !Fire(HeroPos) && !State->bInCombat && HP > 0 && BossHP > 0);
            B11_REQUIRE("reset_masks", CountRoots(*Grid,Strip+X,false,&MaskPoint)>0 && CheckMasks(false));
            UKismetMaterialLibrary::SetVectorParameterValue(W,MPC,TEXT("WindDirection"),FLinearColor(Heading.X,Heading.Y,0,1));
            UKismetMaterialLibrary::SetScalarParameterValue(W,MPC,TEXT("WindStrength"),Wind.Size());
            if (Attempt == 1)
            {
                TArray<FRTPSGrassCutPiece> Pieces;
                const FVector Ground(Strip.X+100,Strip.Y,Grid->GetGrassMapSample(Strip+X).GroundZ);
                const FRTPSBladePath Sweep[] = {{Ground,Ground+FVector(0,0,60),72}};
                H->GrassBend->PushGrass(Ground,FVector::ZeroVector,130,1);
                RTPSGrassCut::Capture(*H,nullptr,Pieces,Ground,72,Sweep);
                const auto Cut = Grid->GetCellAtLocation(Strip+X);
                B11_REQUIRE("stump_fuel", !Pieces.IsEmpty() && Cut.StumpFuel > 0);
                RTPSGrassCut::Capture(*H,nullptr,Pieces,Ground,72,Sweep);
                B11_REQUIRE("repeat_cut_empty", Pieces.IsEmpty());
                RTPSRuntimeTest::Emit(TEXT("fire_cut"), {{TEXT("stump_fuel"), LexToString(Cut.StumpFuel)},
                    {TEXT("stumps"),LexToString(Cut.StumpCount)},{TEXT("instances"),LexToString(Cut.InstanceCount)},
                    {TEXT("cell"),Grid->CellCoordinates(Strip+X).ToString()},
                    {TEXT("repeat_roots"), LexToString(Pieces.Num())}});
            }
            Step = 1;
            Start = Now;
            return;
        }
        if (Step == 1)
        {
            if (Attempt==1 && Age>=.15 && !bMasksChecked)
            {
                B11_REQUIRE("cut_bend_masks",CheckMasks(true));
                bMasksChecked = true;
            }
            if (!Niagara.IsValid()) return Finish(Mode,TEXT("npc_instance"));
            const auto Dir = Niagara->GetColorParameter(TEXT("WindDirection"));
            const float Strength = Niagara->GetFloatParameter(TEXT("WindStrength"));
            if (!Grid->GetFireWind().Equals(Wind,.001) || !FVector(Dir.R,Dir.G,0).Equals(Heading,.001) ||
                !FMath::IsNearlyEqual(Strength, float(Wind.Size()),.001f))
            {
                if (Age > 4) return Finish(Mode,TEXT("wind_sync"));
                return;
            }
            if (Attempt == 1 && Grid->GetCellAtLocation(Strip+X).Fuel > 0)
            {
                if (Age > 7) return Finish(Mode,TEXT("strip_fuel_not_empty"));
                return;
            }
            RTPSRuntimeTest::Emit(TEXT("fire_setup"),{{TEXT("case"),LexToString(Attempt)},
                {TEXT("hero"),H->GetName()},{TEXT("knight"),K->GetName()},{TEXT("origin"),Grid->CellCoordinates(Origin).ToString()},
                {TEXT("normal_cell"),Grid->CellCoordinates(Normal).ToString()},{TEXT("strip"),Grid->CellCoordinates(Strip).ToString()},
                {TEXT("initial_wind"),InitialWind.ToString()},{TEXT("wind"),Grid->GetFireWind().ToString()},
                {TEXT("npc"),FVector(Dir.R,Dir.G,Strength).ToString()},{TEXT("interval"),LexToString(Mode.FireInterval)},
                {TEXT("damage"),LexToString(Mode.FireDamage)},{TEXT("gap_fuel"),LexToString(Grid->GetCellAtLocation(Strip+X).Fuel)},
                {TEXT("type"),LexToString(int32(Grid->GetGrassMapSample(Origin).Type))},
                {TEXT("normal"),LexToString(int32(Grid->GetGrassMapSample(Normal).Type))}});
            B11_REQUIRE("dry_source", Grid->GetGrassMapSample(Origin).Type == ERTPSGrassType::Dry);
            B11_REQUIRE("normal_source", Grid->GetGrassMapSample(Normal).Type == ERTPSGrassType::Normal);
            B11_REQUIRE("direct_ignition", Grid->TryIgniteCell(Origin) && Grid->TryIgniteCell(Normal) && Grid->TryIgniteCell(Strip));
            B11_REQUIRE("no_duplicate", !Grid->TryIgniteCell(Origin) && !Fire(Origin)->SpreadFrom.IsSet());
            B11_REQUIRE("strip_fuel", Attempt == 1 ? !Grid->TryIgniteCell(Strip+X) : Grid->GetCellAtLocation(Strip+X).Fuel > 0);
            for (int I=0; I <= (Attempt==1 ? 4 : 0); ++I)
                if (!Grid->TryIgniteCell(HeroPos+I*X)) return Finish(Mode,TEXT("hero_lane"));
            if (Attempt == 2)
            {
                auto* Box = NewObject<UBoxComponent>(&Mode);
                Box->SetBoxExtent(FVector(95,95,10));
                Box->SetCollisionProfileName(TEXT("BlockAll"));
                Box->SetWorldLocation(Move->GetActorFeetLocation()+FVector(0,0,110));
                Box->RegisterComponent();
                Platform = Box;
                Place(HeroPos+FVector(0,0,120));
            }
            Start = Now;
            Step = 2;
            return;
        }
        if (Step == 2)
        {
            if (Age < .25) return;
            B11_REQUIRE("idle_safe", HP == HeroHP && BossHP == KnightHP && Burning(Origin) && Burning(HeroPos));
            if (Attempt == 1)
            {
                H->SetActorRotation(FRotator::ZeroRotator);
                B11_REQUIRE("roll", H->Combat->TryActivateAbilityByClass(URTPSRollAbility::StaticClass()) && H->bRolling && H->Combat->IsInvulnerable());
            }
            if (Attempt == 3)
            {
                Move->SetMovementMode(MOVE_Falling);
                Move->Velocity.Z = 510;
            }
            State->bInCombat = true;
            Step = 3;
            return;
        }
        if (Step == 3)
        {
            const bool Protected = Attempt == 1 ? H->Combat->IsInvulnerable() && H->bRolling && Move->IsMovingOnGround() :
                Attempt == 2 ? Move->IsMovingOnGround() && Move->CurrentFloor.HitResult.GetComponent()==Platform.Get() :
                Move->IsFalling();
            if (Protected && Burning(H->GetActorLocation()))
            {
                if (HP != HeroHP) return Finish(Mode,TEXT("protected_damage"));
                ++ProtectedFrames;
                Gap = FMath::Max(Gap, Move->GetActorFeetLocation().Z - Grid->GetGrassMapSample(H->GetActorLocation()).GroundZ);
            }
            if (Age < 1.1) return;
            B11_REQUIRE("protected_contact", ProtectedFrames >= 2);
            if (Attempt == 2)
            {
                B11_REQUIRE("platform_safe", Gap > 100 && HP == HeroHP);
                Platform->DestroyComponent();
                Move->SetMovementMode(MOVE_Falling);
            }
            if (Attempt == 1) B11_REQUIRE("rolled_across_cells", FVector::Dist2D(HeroPos,H->GetActorLocation()) > 300);
            if (Attempt == 3) B11_REQUIRE("airborne", Gap > 50);
            RTPSRuntimeTest::Emit(TEXT("fire_protection"),{{TEXT("case"),LexToString(Attempt)},
                {TEXT("kind"),Attempt==1?TEXT("roll"):Attempt==2?TEXT("platform"):TEXT("airborne")},
                {TEXT("protected_frames"),LexToString(ProtectedFrames)},{TEXT("max_gap_cm"),LexToString(Gap)},
                {TEXT("hp_while_protected"),LexToString(HeroHP)}});
            Step = 4;
        }
        if (Step>=4 && Step<=5 && Burnout < 0 && !Burning(Origin)) Burnout = Age;
        if (Step == 4)
        {
            if (Age < 3.65) return;
            B11_REQUIRE("both_damaged", HP <= HeroHP-2*Mode.FireDamage && BossHP <= KnightHP-2*Mode.FireDamage);
            B11_REQUIRE("normal_neighbor", Fire(Normal+Y) && Fire(Normal+Y)->ScorchAmount > 0 && !Burning(Normal+Y));
            Place(Normal+Y);
            FinalHP = HP;
            Step = 5;
            return;
        }
        if (Step == 5)
        {
            if (Age < 7.15) return;
            B11_REQUIRE("scorch_safe", HP == FinalHP && Move->IsMovingOnGround() && !Burning(Normal+Y));
            B11_REQUIRE("normal_remains", Fire(Normal)->FireState == ERTPSGrassFireState::Burned &&
                Grid->GetCellAtLocation(Normal).InstanceCount > 0 && !Grid->TryIgniteCell(Normal));
            B11_REQUIRE("dry_consumed", Fire(Origin)->FireState == ERTPSGrassFireState::Consumed &&
                Grid->GetCellAtLocation(Origin).InstanceCount == 0 && !Grid->TryIgniteCell(Origin));
            auto Delay = [&](FVector Offset)
            {
                auto* F = Fire(Origin+Offset);
                return F && F->SpreadFrom.IsSet() && F->SpreadFrom.GetValue() == Grid->CellCoordinates(Origin)
                    ? F->IgnitedAt-Start : -1.;
            };
            const FVector Axis = Attempt == 2 ? Y : X;
            auto* Third = Fire(Origin+2*Axis);
            const double Chain = Third && Third->SpreadFrom.IsSet() && Third->SpreadFrom.GetValue()==Grid->CellCoordinates(Origin+Axis)
                ? Third->IgnitedAt-Start : -1.;
            const auto* Far = Fire(Strip+2*X);
            const bool Crossed = Far && Far->SpreadFrom.IsSet() && Far->SpreadFrom.GetValue()==Grid->CellCoordinates(Strip+X);
            RTPSRuntimeTest::Emit(TEXT("fire_spread"),{{TEXT("case"),LexToString(Attempt)},
                {TEXT("px"),LexToString(Delay(X))},{TEXT("nx"),LexToString(Delay(-X))},
                {TEXT("py"),LexToString(Delay(Y))},{TEXT("ny"),LexToString(Delay(-Y))},
                {TEXT("burnout"),LexToString(Burnout)},{TEXT("third"),LexToString(Chain)},
                {TEXT("strip_crossed"),LexToString(Crossed)},{TEXT("hero_hp"),LexToString(HP)},
                {TEXT("knight_hp"),LexToString(BossHP)},{TEXT("scorch"),LexToString(Fire(Normal+Y)->ScorchAmount)}});
            B11_REQUIRE("spread_from", Delay(X)>0 && Delay(-X)>0 && Delay(Y)>0 && Delay(-Y)>0);
            B11_REQUIRE("chain_delay", Burnout>0 && Chain>=Burnout);
            B11_REQUIRE("firebreak", Attempt==1 ? !Burning(Strip+2*X) && !Grid->IsBurnt(Strip+2*X) : Crossed);
            B11_REQUIRE("finish", K->Combat->ApplyHit(H,ERTPSDamageKind::Weapon,200,0));
            Step = 6;
            return;
        }
        if (Step == 6)
        {
            if (State->Result == ERTPSDuelResult::Fighting) return;
            B11_REQUIRE("victory", State->Result == ERTPSDuelResult::Victory && !State->bInCombat);
            B11_REQUIRE("remaining_fire", Grid->TryIgniteCell(Normal+Y));
            EndTime = Now;
            Step = 7;
            return;
        }
        if (Step == 7 && Now-EndTime > 2*Mode.FireInterval)
        {
            B11_REQUIRE("duel_end_safe", HP==FinalHP && Move->IsMovingOnGround() &&
                Grid->IsBurningAtSurface(Move->GetActorFeetLocation(),Mode.FireHeightTolerance));
            if (Attempt != 1) return Finish(Mode,nullptr);
            for (auto Source : Sources)
            {
                if (!Source.IsValid()) return Finish(Mode,TEXT("pcg_unloaded"));
                Source->CleanupLocal(true);
            }
            Step = 8;
            return;
        }
        if (Step == 8)
        {
            for (auto Source : Sources)
                if (!Source.IsValid() || Source->IsCleaningUp() || Source->bGenerated) return;
            B11_REQUIRE("pcg_cleanup", CountRoots(*Grid,Normal)==0);
            for (auto Source : Sources) Source->GenerateLocal(true);
            Step = 9;
            return;
        }
        if (Step == 9)
        {
            for (auto Source : Sources)
                if (!Source.IsValid() || Source->IsGenerating() || !Source->bGenerated) return;
            if (bBaseline)
            {
                bBaseline = false;
                Step = 10;
                return;
            }
            const int32 Remaining = CountRoots(*Grid,Normal);
            const int32 DryRoots = CountRoots(*Grid,Origin);
            const int32 CutRoots = CountRoots(*Grid,Strip+X);
            if ((Remaining!=NormalRoots || DryRoots || CutRoots) && Now < Deadline-1) return;
            RTPSRuntimeTest::Emit(TEXT("fire_pcg"),{{TEXT("sources"),LexToString(Sources.Num())},
                {TEXT("normal_before"),LexToString(NormalRoots)},{TEXT("normal_after"),LexToString(Remaining)},
                {TEXT("consumed_after"),LexToString(DryRoots)},{TEXT("cut_after"),LexToString(CutRoots)},
                {TEXT("scorch"),LexToString(Fire(Normal) ? Fire(Normal)->ScorchAmount : 0.f)}});
            B11_REQUIRE("pcg_restore", Remaining==NormalRoots && !DryRoots && !CutRoots &&
                Fire(Normal) && Fire(Normal)->ScorchAmount==1 && Grid->IsBurnt(Normal) &&
                Grid->IsBurnt(Origin) && !Grid->TryIgniteCell(Strip+X));
            Finish(Mode,nullptr);
        }
#undef B11_REQUIRE
    }
};

void StartMeadowFireProbe(ARTPSBossGameMode& Mode)
{
    if (RTPSRuntimeTest::Directory().IsEmpty() || !FParse::Param(FCommandLine::Get(),TEXT("RTPSMeadowFireTest"))) return;
    static int Attempt = 0;
    auto Probe = MakeShared<FRTPSMeadowFireProbe>();
    Probe->Attempt = ++Attempt;
    Probe->Deadline = Mode.GetWorld()->GetTimeSeconds()+35;
    Mode.GetWorldTimerManager().SetTimer(Probe->Timer, FTimerDelegate::CreateWeakLambda(&Mode,[Probe,&Mode]()
    {
        const auto Active = Probe;
        Active->Tick(Mode);
    }), .02f,true,.6f);
}
#endif

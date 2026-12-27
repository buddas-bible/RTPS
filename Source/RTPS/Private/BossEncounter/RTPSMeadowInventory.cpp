#include "BossEncounter/RTPSMeadowInventory.h"
#include "BossEncounter/RTPSBladeComponent.h"
#include "BossEncounter/RTPSBossEncounter.h"
#include "BossEncounter/RTPSCombatAttributes.h"
#include "BossEncounter/RTPSCombatSystem.h"
#include "BossEncounter/RTPSHUDLayout.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "HAL/FileManager.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "UObject/ConstructorHelpers.h"
#if PLATFORM_WINDOWS
#include "Windows/WindowsHWrapper.h"
#endif

namespace MeadowLoot
{
    constexpr double Reach = 240;
    FString Path() { return FPaths::GetPath(FMeadowProfile::Path()) / TEXT("MeadowInventory.sav"); }

    bool Write(URTPSMeadowSave* Save)
    {
        TArray<uint8> Bytes;
        if (!Save->Valid() || !UGameplayStatics::SaveGameToMemory(Save,Bytes)) return false;
        const FString File=Path(), Temp=File+TEXT(".tmp");
        IFileManager::Get().MakeDirectory(*FPaths::GetPath(File),true);
        // Keep the previous save readable on a failed replacement, even at capacity.
        if (Bytes.Num()>=1024*1024 || !FFileHelper::SaveArrayToFile(Bytes,*Temp)) return false;
#if PLATFORM_WINDOWS
        const auto Source=IFileManager::Get().ConvertToAbsolutePathForExternalAppForWrite(*Temp);
        const auto Destination=IFileManager::Get().ConvertToAbsolutePathForExternalAppForWrite(*File);
        return ::MoveFileExW(*Source,*Destination,MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)!=0;
#else
        return IFileManager::Get().Move(*File,*Temp,true);
#endif
    }

    ARTPSMeadowPickup* Spawn(UWorld* World, const FMeadowDrop& Record)
    {
        auto* Actor=World->SpawnActor<ARTPSMeadowPickup>(Record.Location,FRotator::ZeroRotator);
        if (!IsValid(Actor)) return nullptr;
        Actor->Initialize(Record);
        return Actor;
    }
}

ARTPSMeadowPickup::ARTPSMeadowPickup()
{
    auto* Gem=CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Marker"));
    SetRootComponent(Gem);
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Mesh(TEXT("/Engine/BasicShapes/Cube.Cube"));
    Gem->SetStaticMesh(Mesh.Object);
    Gem->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Gem->SetGenerateOverlapEvents(false);
    Gem->SetCanEverAffectNavigation(false);
    Gem->SetCastShadow(false);
}

void ARTPSMeadowPickup::Initialize(const FMeadowDrop& Drop)
{
    Key=Drop.Key;
    Stack=Drop.Stack;
    SetActorScale3D(Stack.Id==FMeadowItem::Sword.Id ? FVector(.045,.045,.52) : FVector(.12));
    SetActorRotation(FRotator(45,0,45));
}

void URTPSMeadowInventory::Enter(ARTPSBossPlayerController& PC)
{
    auto* Hero=CastChecked<ARTPSHero>(PC.GetPawn());
    if (!Save)
    {
        const FString File=MeadowLoot::Path();
        if (IFileManager::Get().FileExists(*File))
        {
            TArray<uint8> Bytes;
            if (IFileManager::Get().FileSize(*File)<1024*1024 && FFileHelper::LoadFileToArray(Bytes,*File))
                Save=Cast<URTPSMeadowSave>(UGameplayStatics::LoadGameFromMemory(Bytes));
            if (!Save || !Save->Valid())
            {
                // Keep the original file intact. Do not replace it with new-game items.
                Save=NewObject<URTPSMeadowSave>(this);
                bWritable=false;
                UE_LOG(LogTemp,Error,TEXT("[BossMeadow] Cannot load inventory %s"),*File);
            }
        }
        else
        {
            Save=NewObject<URTPSMeadowSave>(this);
            Save->Bag.MainHand=FMeadowItem::Sword.Id;
            Save->Bag.Add(FMeadowItem::Potion.Id,3);
            const FVector Feet=Hero->GetCharacterMovement()->GetActorFeetLocation();
            for (int Side : {-1,1})
            {
                const FVector P=Feet+Hero->GetActorForwardVector()*140+Hero->GetActorRightVector()*Side*90+FVector(0,0,60);
                Save->Field.Add(FMeadowDrop{FGuid::NewGuid(),{FMeadowItem::Potion.Id,5},P});
            }
        }
    }
    Hero->Blade->SetEquipped(!Bag().MainHand.IsNone());
    for (const auto& D : Save->Field)
        if (!MeadowLoot::Spawn(PC.GetWorld(),D))
            UE_LOG(LogTemp,Warning,TEXT("[BossMeadow] Failed to restore pickup %s"),*D.Key.ToString());
}

const FMeadowResult* URTPSMeadowInventory::Receipt(FGuid Id) const
{
    return Save->Victories.FindByPredicate([Id](const auto& R){return R.Attempt==Id;});
}

const FMeadowResult* URTPSMeadowInventory::LatestResult() const
{
    for (const auto& R:Save->Victories) if (!R.bClaimed) return &R;
    return Save->Victories.IsEmpty() ? nullptr : &Save->Victories.Last();
}

bool URTPSMeadowInventory::RecordVictory(const FMeadowResult& Result)
{
    if (Receipt(Result.Attempt)) return true;
    if (!bWritable || bUpdating || Result.bClaimed || Result.Loot.IsEmpty()) return false;
    TGuardValue<bool> Guard(bUpdating,true);
    auto* Candidate=DuplicateObject<URTPSMeadowSave>(Save,this);
    Candidate->Victories.Add(Result);
    if (!MeadowLoot::Write(Candidate)) return false;
    Save=Candidate;
    return true;
}

EMeadowClaim URTPSMeadowInventory::Claim(ARTPSBossPlayerController& PC, FGuid Id)
{
    const auto* R=Receipt(Id);
    if (!R || PC.Inventory!=this) return EMeadowClaim::Missing;
    if (R->bClaimed) return EMeadowClaim::AlreadyReceived;
    if (!bWritable || bUpdating) return EMeadowClaim::SaveFailed;
    TGuardValue<bool> Guard(bUpdating,true);
    auto* Candidate=DuplicateObject<URTPSMeadowSave>(Save,this);
    for (const auto& Stack:R->Loot)
        if (!Candidate->Bag.Add(Stack.Id,Stack.Quantity)) return EMeadowClaim::Full;
    Candidate->Victories[R-Save->Victories.GetData()].bClaimed=true;
    if (!MeadowLoot::Write(Candidate)) return EMeadowClaim::SaveFailed;
    Save=Candidate;
    PC.RefreshInventory();
    OnClaim.Broadcast(Id);
    return EMeadowClaim::Received;
}

bool URTPSMeadowInventory::CanEdit(const ARTPSBossPlayerController& PC) const
{
    const auto* H=Cast<ARTPSHero>(PC.GetPawn());
    const auto* S=PC.GetWorld()->GetGameState<ARTPSBossGameState>();
    return Save && bWritable && !bUpdating && S && S->bEncounterReady && !S->bTransitioning &&
        !S->bLayoutEditing && S->Result==ERTPSDuelResult::Fighting &&
        H && H->Combat->CanAct() && !H->bRolling && !H->bCharging && !H->Blade->bAttacking &&
        !H->Combat->IsGuarding() && H->GetCharacterMovement()->IsMovingOnGround();
}

bool URTPSMeadowInventory::Commit(ARTPSBossPlayerController& PC, FMeadowBag Next, TArray<FMeadowDrop> Field)
{
    if (!CanEdit(PC)) return false;
    TGuardValue<bool> Guard(bUpdating,true);
    auto* Candidate=DuplicateObject<URTPSMeadowSave>(Save,this);
    Candidate->Bag=MoveTemp(Next);
    Candidate->Field=MoveTemp(Field);
    if (!MeadowLoot::Write(Candidate)) return false;
    auto* Hero=CastChecked<ARTPSHero>(PC.GetPawn());
    // A swap cannot interrupt an attack. This is the only runtime equipment writer.
    if (Candidate->Bag.MainHand!=Bag().MainHand && !Hero->Blade->SetEquipped(!Candidate->Bag.MainHand.IsNone()))
    {
        bWritable=MeadowLoot::Write(Save);
        return false;
    }
    Save=Candidate;
    PC.RefreshInventory();
    return true;
}

ARTPSMeadowPickup* URTPSMeadowInventory::Nearest(const ARTPSBossPlayerController& PC) const
{
    if (!PC.GetPawn() || !Save || Save->Field.IsEmpty()) return nullptr;
    ARTPSMeadowPickup* Best=nullptr;
    double Range=FMath::Square(MeadowLoot::Reach);
    for (auto* Item : TActorRange<ARTPSMeadowPickup>(PC.GetWorld()))
    {
        const double Dist=Item->GetSquaredDistanceTo(PC.GetPawn());
        if (Dist<=Range && !Item->IsActorBeingDestroyed()) { Best=Item; Range=Dist; }
    }
    return Best;
}

bool URTPSMeadowInventory::Pickup(ARTPSBossPlayerController& PC, ARTPSMeadowPickup* Item)
{
    if (!CanEdit(PC) || !IsValid(Item) || Item->IsActorBeingDestroyed() || Item->GetWorld()!=PC.GetWorld() ||
        Item->GetSquaredDistanceTo(PC.GetPawn())>FMath::Square(MeadowLoot::Reach)) return false;
    auto Next=Bag();
    auto Field=Save->Field;
    const int32 I=Field.IndexOfByPredicate([Item](const FMeadowDrop& D){return D.Key==Item->Key;});
    if (I==INDEX_NONE || !Next.Add(Field[I].Stack.Id,Field[I].Stack.Quantity)) return false;
    Field.RemoveAt(I);
    if (!Commit(PC,MoveTemp(Next),MoveTemp(Field))) return false;
    Item->Destroy();
    return true;
}

bool URTPSMeadowInventory::Drop(ARTPSBossPlayerController& PC, int32 Slot, int32 Amount)
{
    if (!CanEdit(PC) || Save->Field.Num()>=256) return false;
    auto Next=Bag();
    if (!Next.Remove(Slot,Amount)) return false;
    auto* H=CastChecked<ARTPSHero>(PC.GetPawn());
    const FVector P=H->GetCharacterMovement()->GetActorFeetLocation()+H->GetActorForwardVector()*108;
    FHitResult Floor;
    if (!PC.GetWorld()->LineTraceSingleByChannel(Floor,P+FVector(0,0,80),P-FVector(0,0,100),
        ECC_Visibility,FCollisionQueryParams(SCENE_QUERY_STAT(MeadowDrop),false,H)) ||
        !H->GetCharacterMovement()->IsWalkable(Floor)) return false;
    const FVector Point=Floor.ImpactPoint+FVector(0,0,60);
    // Prevent accidentally stacking two pickups at the same point.
    for (const auto& D:Save->Field)
        if (FVector::DistSquared(D.Location,Point)<FMath::Square(30.)) return false;
    FMeadowDrop Record{FGuid::NewGuid(),{Bag().Slots[Slot].Id,Amount},Point};
    auto* Actor=MeadowLoot::Spawn(PC.GetWorld(),Record);
    if (!Actor) return false;
    auto Field=Save->Field;
    Field.Add(Record);
    if (Commit(PC,MoveTemp(Next),MoveTemp(Field))) return true;
    Actor->Destroy();
    return false;
}

bool URTPSMeadowInventory::Split(ARTPSBossPlayerController& PC, int32 Slot, int32 Amount)
{
    auto Next=Bag();
    return Next.Split(Slot,Amount) && Commit(PC,MoveTemp(Next),Save->Field);
}

bool URTPSMeadowInventory::Merge(ARTPSBossPlayerController& PC, int32 From, int32 Into)
{
    auto Next=Bag();
    return Next.Merge(From,Into) && Commit(PC,MoveTemp(Next),Save->Field);
}

bool URTPSMeadowInventory::ToggleSword(ARTPSBossPlayerController& PC)
{
    auto Next=Bag();
    return Next.ToggleSword() && Commit(PC,MoveTemp(Next),Save->Field);
}

bool URTPSMeadowInventory::Drink(ARTPSBossPlayerController& PC, int32 Slot)
{
    auto Next=Bag();
    if (Slot==INDEX_NONE)
        Slot=Next.Slots.IndexOfByPredicate([](const FMeadowStack& S){ return S.Id==FMeadowItem::Potion.Id; });
    if (!Next.Slots.IsValidIndex(Slot) || Next.Slots[Slot].Id!=FMeadowItem::Potion.Id || !Next.Remove(Slot,1)) return false;
    auto* H=CastChecked<ARTPSHero>(PC.GetPawn());
    if (H->Attributes->GetHealth()>=H->Attributes->GetMaxHealth()) return false;
    const auto Before=Bag();
    if (!Commit(PC,MoveTemp(Next),Save->Field)) return false;
    if (H->Combat->Restore(FMeadowItem::Potion.Heal,0)) return true;
    Commit(PC,Before,Save->Field);
    return false;
}

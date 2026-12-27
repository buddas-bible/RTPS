#include "BossEncounter/RTPSMeadowInventory.h"

const FMeadowItem FMeadowItem::Potion{TEXT("Potion"), TEXT("회복약"), 10, EMeadowGearSlot::None, 40, EMeadowItemIcon::Flask};
const FMeadowItem FMeadowItem::Sword{TEXT("Sword"), TEXT("한손검"), 1, EMeadowGearSlot::MainHand, 0, EMeadowItemIcon::Blade};

const FMeadowItem FMeadowItem::Seal{TEXT("AshSeal"), TEXT("잿빛 인장"), 99, EMeadowGearSlot::None, 0, EMeadowItemIcon::Seal};

const FMeadowItem* FMeadowItem::Find(FName Id)
{
    return Id==Potion.Id ? &Potion : Id==Sword.Id ? &Sword : Id==Seal.Id ? &Seal : nullptr;
}

bool FMeadowStack::Valid() const
{
    if (Empty()) return Id.IsNone();
    const auto* Item = FMeadowItem::Find(Id);
    return Item && Quantity>0 && Quantity<=Item->Limit;
}

int32 FMeadowBag::Count(FName Id) const
{
    int32 Total = 0;
    for (const auto& S : Slots) if (S.Id==Id) Total+=S.Quantity;
    return Total;
}

bool FMeadowBag::Add(FName Id, int32 Amount)
{
    const auto* Item = FMeadowItem::Find(Id);
    if (!Item || Amount<=0) return false;
    int32 Space = 0;
    for (const auto& S : Slots)
        if (S.Empty() || S.Id==Id) Space+=Item->Limit-S.Quantity;
    if (Amount>Space) return false;
    // Complete partial stacks first. Never leave a half-collected pickup on failure.
    for (bool Empty : {false,true})
        for (auto& S : Slots)
        {
            if (S.Empty()!=Empty || (!Empty && S.Id!=Id)) continue;
            const int32 N = FMath::Min(Amount,Item->Limit-S.Quantity);
            S.Id=Id;
            S.Quantity+=N;
            Amount-=N;
            if (!Amount) return true;
        }
    return false;
}

bool FMeadowBag::Remove(int32 Slot, int32 Amount)
{
    if (!Slots.IsValidIndex(Slot) || Amount<=0 || Amount>Slots[Slot].Quantity) return false;
    auto& S=Slots[Slot];
    S.Quantity-=Amount;
    if (S.Empty()) S.Id=NAME_None;
    return true;
}

bool FMeadowBag::Split(int32 Slot, int32 Amount)
{
    if (!Slots.IsValidIndex(Slot) || Amount<=0 || Amount>=Slots[Slot].Quantity) return false;
    auto* Empty=Slots.FindByPredicate([](const FMeadowStack& S){ return S.Empty(); });
    if (!Empty) return false;
    *Empty={Slots[Slot].Id,Amount};
    return Remove(Slot,Amount);
}

bool FMeadowBag::Merge(int32 From, int32 Into)
{
    if (!Slots.IsValidIndex(From) || !Slots.IsValidIndex(Into) || From==Into ||
        Slots[From].Empty() || Slots[From].Id!=Slots[Into].Id) return false;
    auto& Dest=Slots[Into];
    const auto* Item=FMeadowItem::Find(Dest.Id);
    if (!Item) return false;
    const int32 Moved=FMath::Min(Slots[From].Quantity,Item->Limit-Dest.Quantity);
    if (!Remove(From,Moved)) return false;
    Dest.Quantity+=Moved;
    return true;
}

bool FMeadowBag::ToggleSword()
{
    if (!MainHand.IsNone())
    {
        if (!Add(MainHand,1)) return false;
        MainHand=NAME_None;
        return true;
    }
    const int32 Slot=Slots.IndexOfByPredicate([](const FMeadowStack& S){ return S.Id==FMeadowItem::Sword.Id; });
    if (!Remove(Slot,1)) return false;
    MainHand=FMeadowItem::Sword.Id;
    return true;
}

bool URTPSMeadowSave::Valid() const
{
    if (Version!=1 || Bag.Slots.Num()!=FMeadowBag::Capacity ||
        (!Bag.MainHand.IsNone() && Bag.MainHand!=FMeadowItem::Sword.Id) || Field.Num()>256) return false;
    for (const auto& S:Bag.Slots) if (!S.Valid()) return false;
    TSet<FGuid> Keys;
    for (const auto& R:Victories)
    {
        if (!R.Attempt.IsValid() || Keys.Contains(R.Attempt) || R.Loot.IsEmpty() ||
            !FMath::IsFinite(R.Seconds) || R.Seconds<0 || !FMath::IsFinite(R.Damage) ||
            R.Damage<0 || R.Dodges<0) return false;
        for (const auto& S:R.Loot) if (!S.Valid() || S.Empty()) return false;
        Keys.Add(R.Attempt);
    }
    for (const auto& D:Field)
    {
        if (!D.Key.IsValid() || Keys.Contains(D.Key) || !D.Stack.Valid() ||
            D.Stack.Empty() || D.Location.ContainsNaN()) return false;
        Keys.Add(D.Key);
    }
    return true;
}

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRTPSBagRules, "RTPS.Boss.Inventory.Stacks",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FRTPSBagRules::RunTest(const FString& Parameters)
{
    FMeadowBag B;
    const FName Id=FMeadowItem::Potion.Id;
    TestTrue(TEXT("8 + 5"),B.Add(Id,8) && B.Add(Id,5) && B.Slots[0].Quantity==10 && B.Slots[1].Quantity==3);
    TestTrue(TEXT("Negative and invalid input"),!B.Add(Id,-1) && !B.Add(Id,MAX_int32) && !B.Remove(1,-2) &&
        !B.Split(-1,2) && !B.Split(1,-2) && !B.Merge(1,1) && !B.Merge(1,0) && !B.Add(TEXT("missing"),1) && B.Count(Id)==13);
    TestTrue(TEXT("Split and capped merge"),B.Split(0,4) && B.Merge(2,1) && B.Merge(1,0) &&
        B.Slots[0].Quantity==10 && B.Slots[1].Quantity==3);
    TestTrue(TEXT("All-or-nothing at capacity"),B.Add(Id,106) && !B.Add(Id,2) && !B.Split(0,1) &&
        !B.Add(FMeadowItem::Sword.Id,1) && B.Count(Id)==119 && B.Add(Id,1) && !B.Add(Id,1) && B.Count(Id)==120);
    B.MainHand=FMeadowItem::Sword.Id;
    TestTrue(TEXT("Full pack preserves equipment"),!B.ToggleSword() && B.MainHand==FMeadowItem::Sword.Id);
    return true;
}
#endif

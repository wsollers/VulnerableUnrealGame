#include "BattleshipGameState.h"
#include "BattleshipPlayerState.h"
#include "Misc/EngineVersionComparison.h"
#include "Net/UnrealNetwork.h"

ABattleshipGameState::ABattleshipGameState()
{
	bReplicates = true;
#if UE_VERSION_OLDER_THAN(5, 5, 0)
	NetUpdateFrequency = 20.0f;
#else
	SetNetUpdateFrequency(20.0f);
#endif

	FMemory::Memzero(RawGridMarks, sizeof(RawGridMarks));

	for (int32 SlotIdx = 0; SlotIdx < 8; ++SlotIdx)
	{
		SlotScoreTable[SlotIdx] = FBattleshipCommanderSlotStats{};
		SlotScoreTable[SlotIdx].CommanderSlot = SlotIdx;
	}
}

void ABattleshipGameState::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);

	DOREPLIFETIME(ABattleshipGameState, CurrentPhase);
	DOREPLIFETIME(ABattleshipGameState, RuleVariant);
	DOREPLIFETIME(ABattleshipGameState, ActiveTurnSlot);
	DOREPLIFETIME(ABattleshipGameState, ShotsRemainingInTurn);
	DOREPLIFETIME(ABattleshipGameState, WinnerSlot);
	DOREPLIFETIME(ABattleshipGameState, SharedArenaDimension);
	DOREPLIFETIME(ABattleshipGameState, CommanderRoster);
	DOREPLIFETIME(ABattleshipGameState, ReplicatedSalvoHistory);
}

void ABattleshipGameState::MulticastNotifySalvoImpact_Implementation(const FBattleshipSalvoResult& SalvoResult)
{
	if (!HasAuthority())
	{
		ReplicatedSalvoHistory.Add(SalvoResult);
	}

	if (SalvoResult.TargetSlot >= 0 && SalvoResult.TargetSlot < 8
		&& SalvoResult.GridX >= 0 && SalvoResult.GridX < 10
		&& SalvoResult.GridY >= 0 && SalvoResult.GridY < 10)
	{
		const int32 CellIdx = SalvoResult.GridY * 10 + SalvoResult.GridX;
		EBattleshipCellMark Mark = EBattleshipCellMark::Miss;
		if (SalvoResult.bShipSunk)
		{
			Mark = EBattleshipCellMark::Sunk;
		}
		else if (SalvoResult.OutcomeCode >= 3)
		{
			Mark = EBattleshipCellMark::Hit;
		}
		RawGridMarks[SalvoResult.TargetSlot][CellIdx] = static_cast<uint8>(Mark);
	}

	OnSalvoImpactMulticast.Broadcast(SalvoResult);
}

void ABattleshipGameState::MulticastReceiveChatLine_Implementation(
	int32 SenderSlot,
	const FString& SenderCallsign,
	const FString& MessageText)
{
	const FString Formatted = FString::Printf(TEXT("[Slot %d] %s: %s"), SenderSlot, *SenderCallsign, *MessageText);
	FormattedChatLog.Add(Formatted);
	if (FormattedChatLog.Num() > 100)
	{
		FormattedChatLog.RemoveAt(0);
	}

	OnChatLineMulticast.Broadcast(SenderSlot, SenderCallsign, MessageText);
}

void ABattleshipGameState::MulticastSyncFullBoardPlacements_Implementation(
	const TArray<FBattleshipVesselPlacement>& AllPlayerVessels)
{
	SyncedBoardPlacements = AllPlayerVessels;
}

TArray<FBattleshipVesselPlacement> ABattleshipGameState::BuildFogFilteredVesselsForViewer(int32 ViewerSlot) const
{
	TArray<FBattleshipVesselPlacement> VisibleVessels;
	const TArray<FBattleshipVesselPlacement>& SourceVessels = HasAuthority()
		? AuthoritativeVesselPlacements
		: SyncedBoardPlacements;

	for (const FBattleshipVesselPlacement& Vessel : SourceVessels)
	{
		if (Vessel.OwnerSlot == ViewerSlot || Vessel.IsSunk())
		{
			VisibleVessels.Add(Vessel);
		}
	}

	return VisibleVessels;
}

EBattleshipCellMark ABattleshipGameState::GetVisibleGridCellMark(
	int32 BoardSlot,
	int32 GridX,
	int32 GridY,
	int32 ViewerSlot) const
{
	if (BoardSlot < 0 || BoardSlot >= 8 || GridX < 0 || GridX >= 10 || GridY < 0 || GridY >= 10)
	{
		return EBattleshipCellMark::Water;
	}

	const int32 CellIdx = GridY * 10 + GridX;
	const EBattleshipCellMark StoredMark = static_cast<EBattleshipCellMark>(RawGridMarks[BoardSlot][CellIdx]);
	if (StoredMark == EBattleshipCellMark::Vessel
		&& BoardSlot != ViewerSlot
		&& CurrentPhase != EBattleshipPhase::PostMatch)
	{
		return EBattleshipCellMark::Water;
	}

	return StoredMark;
}

FBattleshipCommanderSlotStats ABattleshipGameState::GetCommanderStatsForSlot(int32 SlotIndex) const
{
	if (SlotIndex < 0 || SlotIndex >= 8)
	{
		return FBattleshipCommanderSlotStats{};
	}

	return SlotScoreTable[SlotIndex];
}

void ABattleshipGameState::SetCommanderStatsForSlot(int32 SlotIndex, const FBattleshipCommanderSlotStats& InStats)
{
	if (SlotIndex < 0 || SlotIndex >= 8)
	{
		return;
	}

	SlotScoreTable[SlotIndex] = InStats;
	SlotScoreTable[SlotIndex].CommanderSlot = SlotIndex;
}

void ABattleshipGameState::SetCurrentPhase(EBattleshipPhase InPhase)
{
	if (HasAuthority() && CurrentPhase != InPhase)
	{
		CurrentPhase = InPhase;
		OnMatchPhaseReplicated.Broadcast(CurrentPhase);
		ForceNetUpdate();
	}
}

void ABattleshipGameState::SetRuleVariant(EBattleshipRuleVariant InVariant)
{
	if (HasAuthority() && RuleVariant != InVariant)
	{
		RuleVariant = InVariant;
		ForceNetUpdate();
	}
}

void ABattleshipGameState::SetActiveTurnSlot(int32 InTurnSlot)
{
	if (HasAuthority())
	{
		ActiveTurnSlot = FMath::Clamp(InTurnSlot, 0, 7);
		ForceNetUpdate();
	}
}

void ABattleshipGameState::SetShotsRemainingInTurn(int32 InShotsRemaining)
{
	if (HasAuthority())
	{
		ShotsRemainingInTurn = FMath::Max(0, InShotsRemaining);
	}
}

void ABattleshipGameState::SetWinnerSlot(int32 InWinnerSlot)
{
	if (HasAuthority())
	{
		WinnerSlot = InWinnerSlot;
		ForceNetUpdate();
	}
}

void ABattleshipGameState::SetSharedArenaDimension(int32 InDimension)
{
	if (HasAuthority())
	{
		SharedArenaDimension = FMath::Clamp(InDimension, 10, 24);
	}
}

void ABattleshipGameState::SetCommanderRoster(const TArray<FBattleshipPeerDescriptor>& InRoster)
{
	if (HasAuthority())
	{
		CommanderRoster = InRoster;
		ForceNetUpdate();
	}
}

ABattleshipPlayerState* ABattleshipGameState::FindCommanderPlayerState(int32 SlotIndex) const
{
	if (SlotIndex < 0 || SlotIndex >= 8)
	{
		return nullptr;
	}

	for (APlayerState* EntryPS : PlayerArray)
	{
		ABattleshipPlayerState* CmdrPS = Cast<ABattleshipPlayerState>(EntryPS);
		if (CmdrPS && CmdrPS->GetCommanderSlot() == SlotIndex)
		{
			return CmdrPS;
		}
	}

	return nullptr;
}

void ABattleshipGameState::ReplaceAuthoritativeSlotFleet(
	int32 OwnerSlot,
	const TArray<FBattleshipVesselPlacement>& SlotVessels)
{
	AuthoritativeVesselPlacements.RemoveAll([OwnerSlot](const FBattleshipVesselPlacement& Existing)
	{
		return Existing.OwnerSlot == OwnerSlot;
	});

	for (const FBattleshipVesselPlacement& Vessel : SlotVessels)
	{
		FBattleshipVesselPlacement Copy = Vessel;
		Copy.OwnerSlot = OwnerSlot;
		AuthoritativeVesselPlacements.Add(Copy);
	}
}

void ABattleshipGameState::SetAllAuthoritativePlacements(const TArray<FBattleshipVesselPlacement>& InPlacements)
{
	AuthoritativeVesselPlacements = InPlacements;
	if (HasAuthority())
	{
		ReplicatedSalvoHistory.Reset();
	}
}

void ABattleshipGameState::OnRep_CurrentPhase()
{
	OnMatchPhaseReplicated.Broadcast(CurrentPhase);
}

void ABattleshipGameState::OnRep_RuleVariant()
{
}

void ABattleshipGameState::OnRep_ActiveTurnSlot()
{
}

void ABattleshipGameState::OnRep_WinnerSlot()
{
}

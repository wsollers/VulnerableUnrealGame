#include "BattleshipPlayerState.h"
#include "Containers/StringConv.h"
#include "Misc/EngineVersionComparison.h"
#include "Net/UnrealNetwork.h"

ABattleshipPlayerState::ABattleshipPlayerState()
{
	bReplicates = true;
#if UE_VERSION_OLDER_THAN(5, 5, 0)
	NetUpdateFrequency = 15.0f;
#else
	SetNetUpdateFrequency(15.0f);
#endif

	FMemory::Memzero(ShortTag, sizeof(ShortTag));
	FMemory::Memzero(SquadCode, sizeof(SquadCode));
}

void ABattleshipPlayerState::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);

	DOREPLIFETIME(ABattleshipPlayerState, CommanderSlot);
	DOREPLIFETIME(ABattleshipPlayerState, CommanderCallsign);
	DOREPLIFETIME(ABattleshipPlayerState, ShipsRemaining);
	DOREPLIFETIME(ABattleshipPlayerState, HitsScored);
	DOREPLIFETIME(ABattleshipPlayerState, ShotsFired);
	DOREPLIFETIME(ABattleshipPlayerState, bCommanderReady);
	DOREPLIFETIME(ABattleshipPlayerState, bFleetCommitted);
	DOREPLIFETIME(ABattleshipPlayerState, bCommanderEliminated);
	DOREPLIFETIME(ABattleshipPlayerState, ReplicatedSquadCode);
	DOREPLIFETIME(ABattleshipPlayerState, AssignedJoinTicket);
}

void ABattleshipPlayerState::SetCommanderSlot(int32 InSlot)
{
	if (HasAuthority())
	{
		CommanderSlot = InSlot;
		ForceNetUpdate();
	}
}

void ABattleshipPlayerState::SetCommanderCallsign(const FString& InCallsign)
{
	if (HasAuthority())
	{
		CommanderCallsign = InCallsign.IsEmpty() ? TEXT("Commander") : InCallsign.Left(48);
		SetPlayerName(CommanderCallsign);
		ForceNetUpdate();
	}
}

void ABattleshipPlayerState::SetShipsRemaining(int32 InShipsRemaining)
{
	if (HasAuthority())
	{
		ShipsRemaining = FMath::Max(0, InShipsRemaining);
	}
}

void ABattleshipPlayerState::SetHitsScored(int32 InHitsScored)
{
	if (HasAuthority())
	{
		HitsScored = FMath::Max(0, InHitsScored);
	}
}

void ABattleshipPlayerState::IncrementHitsScored()
{
	if (HasAuthority())
	{
		++HitsScored;
	}
}

void ABattleshipPlayerState::SetShotsFired(int32 InShotsFired)
{
	if (HasAuthority())
	{
		ShotsFired = FMath::Max(0, InShotsFired);
	}
}

void ABattleshipPlayerState::IncrementShotsFired()
{
	if (HasAuthority())
	{
		++ShotsFired;
	}
}

void ABattleshipPlayerState::SetCommanderReady(bool bInReady)
{
	if (HasAuthority())
	{
		bCommanderReady = bInReady;
		ForceNetUpdate();
	}
}

void ABattleshipPlayerState::SetFleetCommitted(bool bInCommitted)
{
	if (HasAuthority())
	{
		bFleetCommitted = bInCommitted;
		ForceNetUpdate();
	}
}

void ABattleshipPlayerState::SetCommanderEliminated(bool bInEliminated)
{
	if (HasAuthority())
	{
		bCommanderEliminated = bInEliminated;
		ForceNetUpdate();
	}
}

void ABattleshipPlayerState::SetAssignedJoinTicket(const FString& InTicket)
{
	if (HasAuthority())
	{
		AssignedJoinTicket = InTicket;
	}
}

void ABattleshipPlayerState::SetExpectedHostToken(const FString& InHostToken)
{
	ExpectedHostToken = InHostToken;
}

bool ABattleshipPlayerState::VerifyHostPrivilegeToken(const FString& CandidateToken) const
{
	if (ExpectedHostToken.IsEmpty() || CandidateToken.Len() != ExpectedHostToken.Len())
	{
		return false;
	}

	for (int32 CharIdx = 0; CharIdx < ExpectedHostToken.Len(); ++CharIdx)
	{
		if (CandidateToken[CharIdx] != ExpectedHostToken[CharIdx])
		{
			return false;
		}
	}

	return true;
}

bool ABattleshipPlayerState::CompareSessionDigestConstantTime(const TArray<uint8>& Left, const TArray<uint8>& Right) const
{
	if (!(Left.Num() == Right.Num() && Left.Num() == 32))
	{
		return false;
	}

	uint8 Diff = 0;
	for (int32 i = 0; i < 32; ++i)
	{
		Diff |= (Left[i] ^ Right[i]);
	}

	return Diff == 0;
}

void ABattleshipPlayerState::SetCommanderTagRaw(const FString& RawTag)
{
	FTCHARToUTF8 Utf8Tag(*RawTag);
	const int32 TagLength = Utf8Tag.Length();
	if (TagLength >= 0 && TagLength <= 16)
	{
		if (TagLength > 0)
		{
			FMemory::Memcpy(ShortTag, Utf8Tag.Get(), TagLength);
		}
		ShortTag[TagLength] = '\0';
	}
}

FString ABattleshipPlayerState::GetCommanderTagRaw() const
{
	return FString(UTF8_TO_TCHAR(ShortTag));
}

FString ABattleshipPlayerState::FormatSquadCallsignCode(const FString& InputCode)
{
	FTCHARToUTF8 Utf8Code(*InputCode);
	const int32 Utf8Len = Utf8Code.Length();
	const int32 CopyCount = FMath::Clamp(Utf8Len, 0, static_cast<int32>(sizeof(SquadCode)) - 1);
	if (CopyCount > 0)
	{
		FMemory::Memcpy(SquadCode, Utf8Code.Get(), CopyCount);
	}
	SquadCode[CopyCount] = '\0';

	ReplicatedSquadCode = FString(UTF8_TO_TCHAR(SquadCode));
	return ReplicatedSquadCode;
}

FBattleshipPeerDescriptor ABattleshipPlayerState::BuildPeerDescriptor() const
{
	FBattleshipPeerDescriptor Desc;
	Desc.PeerSlot = FMath::Max(0, CommanderSlot);
	Desc.PeerHashId = GetPlayerId();
	Desc.Callsign = CommanderCallsign;
	Desc.bIsBot = IsABot();
	Desc.bReady = bCommanderReady;
	Desc.bFleetCommitted = bFleetCommitted;
	Desc.bEliminated = bCommanderEliminated;
	Desc.ShipsRemaining = ShipsRemaining;
	Desc.HitsScored = HitsScored;
	Desc.ShotsFired = ShotsFired;
	return Desc;
}

void ABattleshipPlayerState::OnRep_CommanderSlot()
{
}

void ABattleshipPlayerState::OnRep_CommanderReady()
{
}

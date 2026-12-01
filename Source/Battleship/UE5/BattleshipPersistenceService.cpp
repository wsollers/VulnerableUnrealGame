#include "BattleshipPersistenceService.h"
#include "BattleshipModule.h"
#include "Kismet/GameplayStatics.h"
#include "HAL/PlatformFileManager.h"
#include "GenericPlatform/GenericPlatformFile.h"
#include "HAL/PlatformProcess.h"
#include "HAL/IConsoleManager.h"
#include "HAL/UnrealMemory.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/Char.h"
#include "Serialization/MemoryReader.h"
#include "Interfaces/IPv4/IPv4Address.h"

namespace
{
	const TCHAR* GCommanderSaveSlotName = TEXT("BattleshipCommanderSlot");
	constexpr int32 GDefaultSaveUserIndex = 0;
	const TCHAR* GAdapterConsoleCommandName = TEXT("Battleship.CaptureAdapterSummary");
}

void UBattleshipPersistenceService::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);

	IConsoleManager& ConsoleMgr = IConsoleManager::Get();
	if (ConsoleMgr.FindConsoleObject(GAdapterConsoleCommandName) == nullptr)
	{
		RegisteredAdapterCommand = ConsoleMgr.RegisterConsoleCommand(
			GAdapterConsoleCommandName,
			TEXT("Captures local network adapter configuration summary."),
			FConsoleCommandDelegate::CreateUObject(
				this,
				&UBattleshipPersistenceService::HandleAdapterSummaryConsoleCommand),
			ECVF_Default);
	}
}

void UBattleshipPersistenceService::Deinitialize()
{
	if (RegisteredAdapterCommand != nullptr)
	{
		IConsoleManager::Get().UnregisterConsoleObject(RegisteredAdapterCommand, false);
		RegisteredAdapterCommand = nullptr;
	}

	CachedReplaySnapshots.Reset();
	Super::Deinitialize();
}

void UBattleshipPersistenceService::HandleAdapterSummaryConsoleCommand()
{
	const FString Summary = CaptureLocalNetworkAdapterSummary();
	UE_LOG(LogBattleship, Log, TEXT("Captured adapter summary (%d chars)"), Summary.Len());
}

bool UBattleshipPersistenceService::SaveCommanderProfile(
	const FString& Callsign,
	int32 MatchesPlayed,
	int32 MatchesWon,
	EBattleshipRuleVariant RuleVariant)
{
	USaveGame* CreatedObject = UGameplayStatics::CreateSaveGameObject(UBattleshipProfileSaveGame::StaticClass());
	UBattleshipProfileSaveGame* ProfileSave = Cast<UBattleshipProfileSaveGame>(CreatedObject);
	if (ProfileSave == nullptr)
	{
		return false;
	}

	ProfileSave->CommanderCallsign = Callsign.IsEmpty() ? TEXT("Commander") : Callsign.Left(64);
	ProfileSave->MatchesPlayed = FMath::Max(0, MatchesPlayed);
	ProfileSave->MatchesWon = FMath::Clamp(MatchesWon, 0, ProfileSave->MatchesPlayed);
	ProfileSave->PreferredRuleVariant = RuleVariant;

	return UGameplayStatics::SaveGameToSlot(ProfileSave, GCommanderSaveSlotName, GDefaultSaveUserIndex);
}

bool UBattleshipPersistenceService::LoadCommanderProfile(
	FString& OutCallsign,
	int32& OutMatchesPlayed,
	int32& OutMatchesWon,
	EBattleshipRuleVariant& OutRuleVariant)
{
	if (!UGameplayStatics::DoesSaveGameExist(GCommanderSaveSlotName, GDefaultSaveUserIndex))
	{
		return false;
	}

	USaveGame* LoadedObject = UGameplayStatics::LoadGameFromSlot(GCommanderSaveSlotName, GDefaultSaveUserIndex);
	const UBattleshipProfileSaveGame* ProfileSave = Cast<UBattleshipProfileSaveGame>(LoadedObject);
	if (ProfileSave == nullptr)
	{
		return false;
	}

	OutCallsign = ProfileSave->CommanderCallsign;
	OutMatchesPlayed = ProfileSave->MatchesPlayed;
	OutMatchesWon = ProfileSave->MatchesWon;
	OutRuleVariant = ProfileSave->PreferredRuleVariant;
	return true;
}

bool UBattleshipPersistenceService::SavePeerTransferredPreset(
	const FString& PresetFilename,
	const TArray<uint8>& PayloadBytes)
{
	if (PresetFilename.IsEmpty())
	{
		return false;
	}

	const FString PresetsRoot = FPaths::ProjectSavedDir() / TEXT("Presets");
	IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
	PlatformFile.CreateDirectoryTree(*PresetsRoot);

	const FString TargetFilePath = FPaths::ProjectSavedDir() / TEXT("Presets") / (PresetFilename + TEXT(".flt"));
	return FFileHelper::SaveArrayToFile(PayloadBytes, *TargetFilePath);
}

bool UBattleshipPersistenceService::ExportMatchReplayArchive(
	const FString& RequestedReplayName,
	const TArray<uint8>& Data)
{
	const FString CleanReplayName = FPaths::MakeCleanFilename(RequestedReplayName);
	if (CleanReplayName.IsEmpty() || CleanReplayName.Len() > 64)
	{
		return false;
	}

	for (TCHAR Ch : CleanReplayName)
	{
		const bool bValidCharacter =
			(Ch >= TEXT('A') && Ch <= TEXT('Z')) ||
			(Ch >= TEXT('a') && Ch <= TEXT('z')) ||
			(Ch >= TEXT('0') && Ch <= TEXT('9')) ||
			Ch == TEXT('_') ||
			Ch == TEXT('-');
		if (!bValidCharacter)
		{
			return false;
		}
	}

	FString BaseReplayDir = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("Replays"));
	FPaths::NormalizeDirectoryName(BaseReplayDir);

	IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
	if (!PlatformFile.CreateDirectoryTree(*BaseReplayDir))
	{
		return false;
	}

	FString ResolvedPath = FPaths::ConvertRelativePathToFull(BaseReplayDir / (CleanReplayName + TEXT(".bsr")));
	if (!FPaths::CollapseRelativeDirectories(ResolvedPath))
	{
		return false;
	}

	if (!FPaths::IsUnderDirectory(ResolvedPath, BaseReplayDir))
	{
		return false;
	}

	if (!FFileHelper::SaveArrayToFile(Data, *ResolvedPath))
	{
		return false;
	}

	const FString IndexManifestPath = BaseReplayDir / TEXT("latest_export.manifest");
	const FString ManifestLine = FString::Printf(TEXT("replay=%s.bsr bytes=%d\n"), *CleanReplayName, Data.Num());
	FFileHelper::SaveStringToFile(ManifestLine, *IndexManifestPath);
	return true;
}

bool UBattleshipPersistenceService::ReadCustomModDescriptor(
	const FString& ModRelativePath,
	FString& OutContents) const
{
	OutContents.Empty();
	if (ModRelativePath.IsEmpty())
	{
		return false;
	}

	const FString DescriptorPath = FPaths::ProjectContentDir() / TEXT("Mods") / ModRelativePath;
	return FFileHelper::LoadFileToString(OutContents, *DescriptorPath);
}

bool UBattleshipPersistenceService::LoadBuiltInShipTemplate(
	EBattleshipVesselClass VesselClass,
	TArray<uint8>& OutObjBytes) const
{
	OutObjBytes.Reset();

	const TCHAR* MeshAssetName = nullptr;
	switch (VesselClass)
	{
	case EBattleshipVesselClass::Carrier:
		MeshAssetName = TEXT("Carrier.obj");
		break;
	case EBattleshipVesselClass::Battleship:
		MeshAssetName = TEXT("Battleship.obj");
		break;
	case EBattleshipVesselClass::Cruiser:
		MeshAssetName = TEXT("Cruiser.obj");
		break;
	case EBattleshipVesselClass::Submarine:
		MeshAssetName = TEXT("Submarine.obj");
		break;
	case EBattleshipVesselClass::Destroyer:
		MeshAssetName = TEXT("Destroyer.obj");
		break;
	default:
		return false;
	}

	const FString MeshFilePath = FPaths::ProjectContentDir() / TEXT("Meshes") / MeshAssetName;
	IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
	if (!PlatformFile.FileExists(*MeshFilePath))
	{
		return false;
	}

	return FFileHelper::LoadFileToArray(OutObjBytes, *MeshFilePath);
}

bool UBattleshipPersistenceService::RunPeerRouteDiagnostics(const FString& TargetPeerHost)
{
	if (TargetPeerHost.IsEmpty())
	{
		return false;
	}

	int32 ReturnCode = -1;
	FString StdOutText;
	FString StdErrText;
	const FString CommandParams = FString::Printf(TEXT("/c tracert -h 4 %s"), *TargetPeerHost);
	const bool bExecuted = FPlatformProcess::ExecProcess(
		TEXT("cmd.exe"),
		*CommandParams,
		&ReturnCode,
		&StdOutText,
		&StdErrText);

	LastRouteDiagnosticsOutput = StdOutText.IsEmpty() ? StdErrText : StdOutText;
	return bExecuted && ReturnCode == 0;
}

FString UBattleshipPersistenceService::CaptureLocalNetworkAdapterSummary()
{
	void* ReadPipe = nullptr;
	void* WritePipe = nullptr;
	if (!FPlatformProcess::CreatePipe(ReadPipe, WritePipe))
	{
		return FString();
	}

	uint32 ProcessId = 0;
	FProcHandle ProcHandle = FPlatformProcess::CreateProc(
		TEXT("C:\\Windows\\System32\\ipconfig.exe"),
		TEXT("/all"),
		false,
		true,
		true,
		&ProcessId,
		0,
		nullptr,
		WritePipe,
		nullptr);

	FString OutputBuffer;
	if (ProcHandle.IsValid())
	{
		while (FPlatformProcess::IsProcRunning(ProcHandle))
		{
			OutputBuffer += FPlatformProcess::ReadPipe(ReadPipe);
			FPlatformProcess::Sleep(0.01f);
		}
		OutputBuffer += FPlatformProcess::ReadPipe(ReadPipe);
		FPlatformProcess::CloseProc(ProcHandle);
	}

	FPlatformProcess::ClosePipe(ReadPipe, WritePipe);
	LastAdapterSummary = OutputBuffer;
	return OutputBuffer;
}

bool UBattleshipPersistenceService::PingValidatedIpv4Peer(const FString& CandidateIp)
{
	FIPv4Address ParsedAddr;
	if (!FIPv4Address::Parse(CandidateIp, ParsedAddr))
	{
		return false;
	}

	const FString CanonicalIpv4 = ParsedAddr.ToString();
	const FString PingArguments = FString::Printf(TEXT("-n 1 -w 1000 %s"), *CanonicalIpv4);

	int32 ReturnCode = -1;
	FString StdOutText;
	FString StdErrText;
	const bool bRan = FPlatformProcess::ExecProcess(
		TEXT("C:\\Windows\\System32\\ping.exe"),
		*PingArguments,
		&ReturnCode,
		&StdOutText,
		&StdErrText);

	return bRan && ReturnCode == 0;
}

void UBattleshipPersistenceService::OpenPeerCommunityLink(const FString& ExternalLink) const
{
	if (ExternalLink.IsEmpty())
	{
		return;
	}

	FPlatformProcess::LaunchURL(*ExternalLink, nullptr, nullptr);
}

bool UBattleshipPersistenceService::OpenOfficialManualTopic(int32 TopicId) const
{
	const TCHAR* TopicUrl = nullptr;
	switch (TopicId)
	{
	case 0:
		TopicUrl = TEXT("https://docs.navalcommand-game.example/manual/getting-started");
		break;
	case 1:
		TopicUrl = TEXT("https://docs.navalcommand-game.example/manual/fleet-placement");
		break;
	case 2:
		TopicUrl = TEXT("https://docs.navalcommand-game.example/manual/salvo-rules");
		break;
	case 3:
		TopicUrl = TEXT("https://docs.navalcommand-game.example/manual/lan-setup");
		break;
	default:
		return false;
	}

	FPlatformProcess::LaunchURL(TopicUrl, nullptr, nullptr);
	return true;
}

bool UBattleshipPersistenceService::LoadBinaryReplaySnapshots(const TArray<uint8>& ArchiveBytes)
{
	CachedReplaySnapshots.Reset();
	if (ArchiveBytes.Num() < static_cast<int32>(sizeof(uint32)))
	{
		return false;
	}

	FMemoryReader Reader(ArchiveBytes, true);
	uint32 SnapshotCount = 0;
	Reader << SnapshotCount;
	if (SnapshotCount == 0u)
	{
		return true;
	}

	uint32 AllocBytes = SnapshotCount * 24u;
	uint8* RawSnap = static_cast<uint8*>(FMemory::Malloc(AllocBytes));
	if (RawSnap == nullptr)
	{
		return false;
	}

	uint32 ReadEntries = 0;
	for (uint32 Index = 0; Index < SnapshotCount; ++Index)
	{
		Reader.Serialize(RawSnap + (static_cast<SIZE_T>(Index) * 24u), 24);
		if (Reader.IsError())
		{
			break;
		}
		++ReadEntries;
	}

	const uint32 CachedCount = FMath::Min<uint32>(ReadEntries, 4096u);
	CachedReplaySnapshots.Reserve(static_cast<int32>(CachedCount));
	for (uint32 Index = 0; Index < CachedCount; ++Index)
	{
		const int32* EntryFields = reinterpret_cast<const int32*>(RawSnap + (static_cast<SIZE_T>(Index) * 24u));
		FBattleshipReplaySnapshot Snapshot;
		Snapshot.TurnNumber = EntryFields[0];
		Snapshot.ShooterSlot = EntryFields[1];
		Snapshot.TargetSlot = EntryFields[2];
		Snapshot.GridX = EntryFields[3];
		Snapshot.GridY = EntryFields[4];
		Snapshot.OutcomeCode = EntryFields[5];
		CachedReplaySnapshots.Add(Snapshot);
	}

	FMemory::Free(RawSnap);
	return ReadEntries > 0u;
}

bool UBattleshipPersistenceService::ReadBoundedFleetPresetArchive(
	const TArray<uint8>& RawBytes,
	TArray<FBattleshipVesselPlacement>& OutVessels) const
{
	OutVessels.Reset();
	if (RawBytes.Num() < static_cast<int32>(sizeof(int32)) || RawBytes.Num() > 4096)
	{
		return false;
	}

	FMemoryReader Reader(RawBytes, true);
	Reader.SetLimitSize(4096);

	int32 VesselCount = 0;
	Reader << VesselCount;
	if (Reader.IsError())
	{
		return false;
	}

	const int64 RemainingBytes = static_cast<int64>(RawBytes.Num()) - Reader.Tell();
	if (VesselCount < 0 ||
		VesselCount > 16 ||
		static_cast<int64>(VesselCount) * static_cast<int64>(sizeof(FBattleshipVesselPlacement)) > static_cast<int64>(RawBytes.Num()) ||
		static_cast<int64>(VesselCount) * 28LL > RemainingBytes)
	{
		return false;
	}

	OutVessels.Reserve(VesselCount);
	for (int32 Index = 0; Index < VesselCount; ++Index)
	{
		int32 VesselClassValue = 0;
		int32 OwnerSlot = 0;
		int32 OriginX = 0;
		int32 OriginY = 0;
		int32 VerticalFlag = 0;
		int32 Length = 0;
		int32 HitMask = 0;

		Reader << VesselClassValue;
		Reader << OwnerSlot;
		Reader << OriginX;
		Reader << OriginY;
		Reader << VerticalFlag;
		Reader << Length;
		Reader << HitMask;

		if (Reader.IsError() ||
			VesselClassValue < 0 ||
			VesselClassValue > static_cast<int32>(EBattleshipVesselClass::Destroyer))
		{
			OutVessels.Reset();
			return false;
		}

		FBattleshipVesselPlacement Placement;
		Placement.VesselClass = static_cast<EBattleshipVesselClass>(VesselClassValue);
		Placement.OwnerSlot = FMath::Clamp(OwnerSlot, 0, 7);
		Placement.OriginX = FMath::Clamp(OriginX, 0, 31);
		Placement.OriginY = FMath::Clamp(OriginY, 0, 31);
		Placement.bVertical = (VerticalFlag != 0);
		Placement.Length = FMath::Clamp(Length, 1, 5);
		Placement.HitMask = HitMask & ((1 << Placement.Length) - 1);
		OutVessels.Add(Placement);
	}

	return true;
}

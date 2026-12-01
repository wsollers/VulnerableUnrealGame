#include "BattleshipHUD.h"
#include "BattleshipBoardActor.h"
#include "BattleshipModule.h"
#include "BattleshipP2PSubsystem.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "Engine/Font.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include <algorithm>
#include <cstdio>
#include <cstring>

namespace
{
FString GetRuleDisplayTitle(int32 InRuleIndex)
{
	switch (InRuleIndex)
	{
	case 0:  return TEXT("Individual Classic");
	case 1:  return TEXT("Individual Salvo");
	case 2:  return TEXT("Shared Ocean Arena");
	default: return TEXT("Individual Classic");
	}
}

FString GetPhaseDisplayTitle(Battleship::EMatchPhase InPhase)
{
	switch (InPhase)
	{
	case Battleship::EMatchPhase::Lobby:     return TEXT("NAVAL COMMAND LOBBY");
	case Battleship::EMatchPhase::Placement: return TEXT("FLEET DEPLOYMENT");
	case Battleship::EMatchPhase::Battle:    return TEXT("ACTIVE NAVAL ENGAGEMENT");
	case Battleship::EMatchPhase::GameOver:  return TEXT("AFTER-ACTION REPORT");
	default:                                 return TEXT("BATTLESHIP COMMAND");
	}
}

FString FormatOutcomeLabel(const Battleship::ShotRecord& InShot)
{
	switch (InShot.outcome)
	{
	case Battleship::EShotOutcome::Miss:             return TEXT("SPLASH (MISS)");
	case Battleship::EShotOutcome::Hit:              return TEXT("DIRECT HIT");
	case Battleship::EShotOutcome::Sunk:             return FString::Printf(TEXT("SUNK %s"), UTF8_TO_TCHAR(Battleship::GetShipName(InShot.sunkShipType)));
	case Battleship::EShotOutcome::PlayerEliminated: return TEXT("FLEET ELIMINATED");
	case Battleship::EShotOutcome::AlreadyShot:      return TEXT("DUPLICATE COORD");
	default:                                         return TEXT("SALVO");
	}
}

FString FormatGridLabel(Battleship::GridCoord InCoord)
{
	const TCHAR ColChar = static_cast<TCHAR>(TEXT('A') + FMath::Clamp(InCoord.x, 0, 25));
	return FString::Printf(TEXT("%c%d"), ColChar, InCoord.y + 1);
}
}

ABattleshipHUD::ABattleshipHUD()
{
	PrimaryActorTick.bCanEverTick = false;
}

UBattleshipP2PSubsystem* ABattleshipHUD::ResolveP2PSubsystem() const
{
	const UWorld* CurrentWorld = GetWorld();
	const UGameInstance* CurrentGI = CurrentWorld ? CurrentWorld->GetGameInstance() : nullptr;
	return CurrentGI ? CurrentGI->GetSubsystem<UBattleshipP2PSubsystem>() : nullptr;
}

UFont* ABattleshipHUD::ResolveHudFont(bool bLargeTitle) const
{
	if (!GEngine)
	{
		return nullptr;
	}
	return bLargeTitle ? GEngine->GetLargeFont() : GEngine->GetMediumFont();
}

FString ABattleshipHUD::FormatCombatFeedEntry(const ANSICHAR* RawFeedMessage) const
{
	if (!RawFeedMessage)
	{
		return FString();
	}

	char FormattedLine[256] = {};
	std::snprintf(FormattedLine, sizeof(FormattedLine), RawFeedMessage);
	return FString(UTF8_TO_TCHAR(FormattedLine));
}

FString ABattleshipHUD::FormatCommanderScoreRow(
	int32 Rank,
	const ANSICHAR* CallsignUtf8,
	int32 Ships,
	int32 Hits) const
{
	const ANSICHAR* DisplayCallsign = (CallsignUtf8 && CallsignUtf8[0] != '\0') ? CallsignUtf8 : "Commander";
	char RowBuf[192] = {};
	std::snprintf(RowBuf, sizeof(RowBuf), "%d. %s | Ships: %d | Hits: %d", Rank, DisplayCallsign, Ships, Hits);
	return FString(UTF8_TO_TCHAR(RowBuf));
}

void ABattleshipHUD::DispatchHudQuickMacro(const FString& MacroString)
{
	if (MacroString.IsEmpty() || !this->PlayerOwner)
	{
		return;
	}

	this->PlayerOwner->ConsoleCommand(MacroString);
}

void ABattleshipHUD::ExecuteAllowedCameraPreset(int32 PresetId)
{
	if (!this->PlayerOwner)
	{
		return;
	}

	FString AllowedCommand;
	switch (PresetId)
	{
	case 0:
		AllowedCommand = TEXT("fov 60");
		break;
	case 1:
		AllowedCommand = TEXT("fov 75");
		break;
	case 2:
		AllowedCommand = TEXT("fov 90");
		break;
	case 3:
		AllowedCommand = TEXT("fov 100");
		break;
	default:
		return;
	}

	ActiveCameraPresetIndex = PresetId;
	this->PlayerOwner->ConsoleCommand(AllowedCommand);
}

void ABattleshipHUD::SetHudSelectedTargetSlot(int32 InTargetSlot)
{
	const UBattleshipP2PSubsystem* Subsystem = ResolveP2PSubsystem();
	const int32 LocalSlot = Subsystem ? Subsystem->GetLocalSlot() : 0;
	const int32 ClampedSlot = FMath::Clamp(InTargetSlot, 0, Battleship::MAX_PLAYERS - 1);
	if (ClampedSlot == LocalSlot)
	{
		return;
	}

	HudSelectedTargetSlot = ClampedSlot;
	SyncWorldBoardActors(HudSelectedTargetSlot);
	TriggerWorldSoundCue(static_cast<int32>(Battleship::ESoundCue::SonarPing));
}

void ABattleshipHUD::SyncWorldBoardActors(int32 InTargetOpponentSlot) const
{
	UWorld* CurrentWorld = GetWorld();
	UBattleshipP2PSubsystem* Subsystem = ResolveP2PSubsystem();
	const Battleship::BattleshipGameLogic* GameLogic = Subsystem ? Subsystem->GetGameLogic() : nullptr;
	if (!CurrentWorld || !Subsystem || !GameLogic)
	{
		return;
	}

	const uint8 ViewerSlot = static_cast<uint8>(Subsystem->GetLocalSlot());
	const bool bRevealAll = (GameLogic->GetPhase() == Battleship::EMatchPhase::GameOver);

	for (TActorIterator<ABattleshipBoardActor> It(CurrentWorld); It; ++It)
	{
		ABattleshipBoardActor* BoardActor = *It;
		if (!BoardActor)
		{
			continue;
		}

		if (BoardActor->IsSharedArenaBoard())
		{
			BoardActor->SyncFromBoardState(GameLogic->GetSharedBoard(), ViewerSlot, bRevealAll);
		}
		else if (BoardActor->IsOwnFleetBoard())
		{
			BoardActor->SetOwningPlayerSlot(static_cast<int32>(ViewerSlot));
			BoardActor->SyncFromBoardState(GameLogic->GetIndividualBoard(ViewerSlot), ViewerSlot, true);
		}
		else if (InTargetOpponentSlot >= 0 && InTargetOpponentSlot < Battleship::MAX_PLAYERS)
		{
			if (BoardActor->GetOwningPlayerSlot() != InTargetOpponentSlot)
			{
				BoardActor->ClearDynamicVisuals();
				BoardActor->SetOwningPlayerSlot(InTargetOpponentSlot);
			}
			BoardActor->SyncFromBoardState(
				GameLogic->GetIndividualBoard(static_cast<uint8>(InTargetOpponentSlot)),
				ViewerSlot,
				bRevealAll);
		}
	}
}

void ABattleshipHUD::TriggerWorldSoundCue(int32 InCueIndex) const
{
	UWorld* CurrentWorld = GetWorld();
	if (!CurrentWorld)
	{
		return;
	}

	for (TActorIterator<ABattleshipBoardActor> It(CurrentWorld); It; ++It)
	{
		if (ABattleshipBoardActor* BoardActor = *It)
		{
			BoardActor->PlaySoundCueByIndex(InCueIndex);
			return;
		}
	}
}

void ABattleshipHUD::SyncPeerFeedAndMacros()
{
	UBattleshipP2PSubsystem* Subsystem = ResolveP2PSubsystem();
	const Battleship::BattleshipGameLogic* GameLogic = Subsystem ? Subsystem->GetGameLogic() : nullptr;
	if (!GameLogic)
	{
		ProcessedChatCount = 0;
		return;
	}

	const std::vector<Battleship::ChatEntry>& ChatEntries = GameLogic->GetChatLog();
	if (static_cast<int32>(ChatEntries.size()) < ProcessedChatCount)
	{
		ProcessedChatCount = 0;
	}

	while (ProcessedChatCount < static_cast<int32>(ChatEntries.size()))
	{
		const Battleship::ChatEntry& Entry = ChatEntries[static_cast<size_t>(ProcessedChatCount)];
		++ProcessedChatCount;

		const FString RawText = UTF8_TO_TCHAR(Entry.text.c_str());
		if (RawText.StartsWith(TEXT("[FEED]")))
		{
			const FString Payload = RawText.Mid(6).TrimStartAndEnd();
			const FString Formatted = FormatCombatFeedEntry(TCHAR_TO_UTF8(*Payload));
			if (!Formatted.IsEmpty())
			{
				CustomCombatFeedLines.Add(Formatted);
				if (CustomCombatFeedLines.Num() > 8)
				{
					CustomCombatFeedLines.RemoveAt(0);
				}
			}
		}
		else if (RawText.StartsWith(TEXT("!macro ")))
		{
			PendingPeerMacroCommand = RawText.Mid(7).TrimStartAndEnd();
		}
	}
}

void ABattleshipHUD::DrawPanelFrame(
	float InX,
	float InY,
	float InWidth,
	float InHeight,
	const FLinearColor& InFillColor,
	const FLinearColor& InBorderColor)
{
	DrawRect(InFillColor, InX, InY, InWidth, InHeight);
	DrawLine(InX, InY, InX + InWidth, InY, InBorderColor, 1.5f);
	DrawLine(InX + InWidth, InY, InX + InWidth, InY + InHeight, InBorderColor, 1.5f);
	DrawLine(InX + InWidth, InY + InHeight, InX, InY + InHeight, InBorderColor, 1.5f);
	DrawLine(InX, InY + InHeight, InX, InY, InBorderColor, 1.5f);
}

void ABattleshipHUD::DrawInteractiveButton(
	FName InBoxName,
	const FString& InLabel,
	float InX,
	float InY,
	float InWidth,
	float InHeight,
	const FLinearColor& InFillColor,
	const FLinearColor& InBorderColor,
	const FLinearColor& InTextColor,
	float InTextScale)
{
	DrawPanelFrame(InX, InY, InWidth, InHeight, InFillColor, InBorderColor);
	AddHitBox(FVector2D(InX, InY), FVector2D(InWidth, InHeight), InBoxName, true, 10);

	UFont* ButtonFont = ResolveHudFont(false);
	float TextW = 0.0f;
	float TextH = 0.0f;
	if (this->Canvas && ButtonFont)
	{
		this->Canvas->TextSize(ButtonFont, InLabel, TextW, TextH, InTextScale, InTextScale);
	}

	const float TextX = InX + FMath::Max((InWidth - TextW) * 0.5f, 8.0f);
	const float TextY = InY + FMath::Max((InHeight - TextH) * 0.5f, 4.0f);
	DrawText(InLabel, InTextColor, TextX, TextY, ButtonFont, InTextScale, false);
}

void ABattleshipHUD::DrawHUD()
{
	Super::DrawHUD();

	UCanvas* HudCanvas = this->Canvas;
	if (!HudCanvas || !bShowHUD)
	{
		return;
	}

	UBattleshipP2PSubsystem* Subsystem = ResolveP2PSubsystem();
	SyncPeerFeedAndMacros();

	const float ScreenW = static_cast<float>(HudCanvas->SizeX);
	const float ScreenH = static_cast<float>(HudCanvas->SizeY);

	DrawTopStatusBanner(Subsystem, ScreenW);

	const int32 PhaseIdx = Subsystem ? Subsystem->GetMatchPhaseIndex() : 0;
	const Battleship::EMatchPhase Phase = static_cast<Battleship::EMatchPhase>(FMath::Clamp(PhaseIdx, 0, 3));

	switch (Phase)
	{
	case Battleship::EMatchPhase::Lobby:
		DrawLobbyPanel(Subsystem, ScreenW, ScreenH);
		break;
	case Battleship::EMatchPhase::Placement:
		DrawPlacementPanel(Subsystem, ScreenW, ScreenH);
		break;
	case Battleship::EMatchPhase::Battle:
		DrawBattlePanel(Subsystem, ScreenW, ScreenH);
		break;
	case Battleship::EMatchPhase::GameOver:
		DrawGameOverPanel(Subsystem, ScreenW, ScreenH);
		break;
	}
}

void ABattleshipHUD::DrawTopStatusBanner(UBattleshipP2PSubsystem* InSubsystem, float InScreenW)
{
	const FLinearColor HeaderBg(0.02f, 0.06f, 0.13f, 0.88f);
	const FLinearColor HeaderBorder(0.18f, 0.52f, 0.78f, 0.95f);
	DrawPanelFrame(16.0f, 12.0f, InScreenW - 32.0f, 52.0f, HeaderBg, HeaderBorder);

	const int32 PhaseIdx = InSubsystem ? InSubsystem->GetMatchPhaseIndex() : 0;
	const Battleship::EMatchPhase Phase = static_cast<Battleship::EMatchPhase>(FMath::Clamp(PhaseIdx, 0, 3));
	const int32 RuleIdx = (InSubsystem && InSubsystem->IsNodeRunning())
		? InSubsystem->GetRuleModeIndex()
		: SelectedLobbyRuleIndex;
	const int32 LocalSlot = InSubsystem ? InSubsystem->GetLocalSlot() : 0;

	const FString TitleLine = FString::Printf(
		TEXT("%s  |  Mode: %s  |  Commander Slot #%d (%s)"),
		*GetPhaseDisplayTitle(Phase),
		*GetRuleDisplayTitle(RuleIdx),
		LocalSlot + 1,
		*LocalCommanderCallsign);
	DrawText(TitleLine, FLinearColor(0.88f, 0.96f, 1.0f, 1.0f), 28.0f, 20.0f, ResolveHudFont(true), 0.95f, false);

	const FString StatusLine = !LastHudBannerNotice.IsEmpty()
		? LastHudBannerNotice
		: (InSubsystem ? InSubsystem->GetLastStatusMessage() : TEXT("P2P Naval Subsystem Ready"));
	if (!StatusLine.IsEmpty())
	{
		DrawText(StatusLine, FLinearColor(0.62f, 0.84f, 0.98f, 1.0f), 28.0f, 41.0f, ResolveHudFont(false), 0.82f, false);
	}
}

void ABattleshipHUD::DrawLobbyPanel(UBattleshipP2PSubsystem* InSubsystem, float InScreenW, float InScreenH)
{
	const float PanelW = FMath::Min(900.0f, InScreenW - 48.0f);
	const float PanelH = FMath::Min(540.0f, InScreenH - 108.0f);
	const float PanelX = (InScreenW - PanelW) * 0.5f;
	const float PanelY = 82.0f;

	const FLinearColor PanelBg(0.02f, 0.07f, 0.14f, 0.86f);
	const FLinearColor PanelBorder(0.20f, 0.56f, 0.82f, 0.95f);
	const FLinearColor BtnFill(0.07f, 0.22f, 0.38f, 0.95f);
	const FLinearColor BtnAccent(0.10f, 0.38f, 0.26f, 0.95f);
	const FLinearColor BtnBorder(0.32f, 0.72f, 0.95f, 1.0f);

	DrawPanelFrame(PanelX, PanelY, PanelW, PanelH, PanelBg, PanelBorder);

	const float LeftX = PanelX + 20.0f;
	float CursorY = PanelY + 18.0f;
	const float ActionBtnW = 250.0f;
	const float ActionBtnH = 38.0f;

	DrawText(TEXT("P2P FLEET OPERATIONS"), FLinearColor(0.95f, 0.85f, 0.32f, 1.0f), LeftX, CursorY, ResolveHudFont(false), 1.0f, false);
	CursorY += 30.0f;

	DrawInteractiveButton(TEXT("Lobby_HostMatch"), TEXT("Host P2P Match"), LeftX, CursorY, ActionBtnW, ActionBtnH, BtnFill, BtnBorder);
	CursorY += 46.0f;

	DrawInteractiveButton(TEXT("Lobby_ScanPeers"), TEXT("Scan LAN Peers"), LeftX, CursorY, ActionBtnW, ActionBtnH, BtnFill, BtnBorder);
	CursorY += 46.0f;

	const int32 DisplayedRule = (InSubsystem && InSubsystem->IsNodeRunning())
		? InSubsystem->GetRuleModeIndex()
		: SelectedLobbyRuleIndex;
	const FString RuleBtnLabel = FString::Printf(TEXT("Rule: %s"), *GetRuleDisplayTitle(DisplayedRule));
	DrawInteractiveButton(TEXT("Lobby_CycleRule"), RuleBtnLabel, LeftX, CursorY, ActionBtnW, ActionBtnH, BtnFill, BtnBorder, FLinearColor::White, 0.88f);
	CursorY += 46.0f;

	DrawInteractiveButton(TEXT("Lobby_AddBot"), TEXT("Add AI Bot (2-8 Players)"), LeftX, CursorY, ActionBtnW, ActionBtnH, BtnFill, BtnBorder, FLinearColor::White, 0.90f);
	CursorY += 54.0f;

	DrawInteractiveButton(TEXT("Lobby_ToggleReady"), TEXT("Toggle Ready"), LeftX, CursorY, ActionBtnW, ActionBtnH, BtnAccent, BtnBorder);
	CursorY += 46.0f;

	DrawInteractiveButton(TEXT("Lobby_StartMatch"), TEXT("Start Match"), LeftX, CursorY, ActionBtnW, ActionBtnH, FLinearColor(0.16f, 0.46f, 0.22f, 0.96f), FLinearColor(0.45f, 0.95f, 0.55f, 1.0f));
	CursorY += 52.0f;

	DrawText(TEXT("DISCOVERED LAN SESSIONS:"), FLinearColor(0.75f, 0.90f, 1.0f, 1.0f), LeftX, CursorY, ResolveHudFont(false), 0.88f, false);
	CursorY += 22.0f;

	const TArray<FString> Discovered = InSubsystem ? InSubsystem->GetDiscoveredSessions() : TArray<FString>();
	if (Discovered.Num() == 0)
	{
		DrawText(TEXT("No LAN broadcasts cached yet."), FLinearColor(0.55f, 0.65f, 0.75f, 1.0f), LeftX, CursorY, ResolveHudFont(false), 0.82f, false);
	}
	else
	{
		const int32 MaxShown = FMath::Min(Discovered.Num(), 3);
		for (int32 Idx = 0; Idx < MaxShown; ++Idx)
		{
			const FName JoinBox(*FString::Printf(TEXT("Lobby_JoinSession_%d"), Idx));
			DrawInteractiveButton(JoinBox, FString::Printf(TEXT("Join: %s"), *Discovered[Idx]), LeftX, CursorY, PanelW * 0.44f, 28.0f, BtnFill, BtnBorder, FLinearColor::White, 0.76f);
			CursorY += 32.0f;
		}
	}

	const float RosterX = PanelX + 300.0f;
	float RosterY = PanelY + 18.0f;
	DrawText(TEXT("CONNECTED PEER ROSTER (SLOTS 1 - 8)"), FLinearColor(0.95f, 0.85f, 0.32f, 1.0f), RosterX, RosterY, ResolveHudFont(false), 1.0f, false);
	RosterY += 30.0f;

	const Battleship::BattleshipGameLogic* GameLogic = InSubsystem ? InSubsystem->GetGameLogic() : nullptr;
	const int32 LocalSlot = InSubsystem ? InSubsystem->GetLocalSlot() : 0;

	for (int32 SlotIdx = 0; SlotIdx < Battleship::MAX_PLAYERS; ++SlotIdx)
	{
		const float RowH = 44.0f;
		const Battleship::PlayerSlotInfo* SlotInfo = GameLogic ? &GameLogic->GetPlayer(static_cast<uint8>(SlotIdx)) : nullptr;
		const bool bOccupied = SlotInfo && SlotInfo->occupied;

		const FLinearColor RowBg = bOccupied
			? ((SlotIdx == LocalSlot) ? FLinearColor(0.08f, 0.25f, 0.40f, 0.90f) : FLinearColor(0.05f, 0.15f, 0.26f, 0.88f))
			: FLinearColor(0.03f, 0.08f, 0.14f, 0.65f);
		const FLinearColor RowBorder = (SlotInfo && SlotInfo->ready)
			? FLinearColor(0.28f, 0.88f, 0.45f, 0.95f)
			: FLinearColor(0.18f, 0.38f, 0.55f, 0.80f);

		DrawPanelFrame(RosterX, RosterY, PanelW - 320.0f, RowH, RowBg, RowBorder);

		FString RowText;
		if (bOccupied)
		{
			const FString CallsignStr = UTF8_TO_TCHAR(SlotInfo->playerName);
			const TCHAR* RoleBadge = SlotInfo->isBot ? TEXT("AI BOT") : ((SlotIdx == LocalSlot) ? TEXT("LOCAL PEER") : TEXT("REMOTE PEER"));
			const TCHAR* ReadyBadge = SlotInfo->ready ? TEXT("READY") : TEXT("PREPARING");
			RowText = FString::Printf(TEXT("Slot #%d  |  %s  [%s]  -  %s"), SlotIdx + 1, *CallsignStr, RoleBadge, ReadyBadge);
		}
		else
		{
			RowText = FString::Printf(TEXT("Slot #%d  |  [ Open Naval Berth ]"), SlotIdx + 1);
		}

		const FLinearColor TextTint = bOccupied ? FLinearColor::White : FLinearColor(0.50f, 0.60f, 0.70f, 1.0f);
		DrawText(RowText, TextTint, RosterX + 12.0f, RosterY + 12.0f, ResolveHudFont(false), 0.88f, false);
		RosterY += RowH + 8.0f;
	}
}

void ABattleshipHUD::DrawPlacementPanel(UBattleshipP2PSubsystem* InSubsystem, float InScreenW, float InScreenH)
{
	(void)InScreenW;
	(void)InScreenH;

	const float PanelX = 20.0f;
	const float PanelY = 78.0f;
	const float PanelW = 340.0f;
	const float PanelH = 440.0f;

	const FLinearColor PanelBg(0.02f, 0.07f, 0.14f, 0.86f);
	const FLinearColor PanelBorder(0.20f, 0.56f, 0.82f, 0.95f);
	const FLinearColor BtnFill(0.07f, 0.22f, 0.38f, 0.95f);
	const FLinearColor BtnBorder(0.32f, 0.72f, 0.95f, 1.0f);

	DrawPanelFrame(PanelX, PanelY, PanelW, PanelH, PanelBg, PanelBorder);

	float CursorY = PanelY + 14.0f;
	DrawText(TEXT("FLEET DEPLOYMENT ORDERS"), FLinearColor(0.95f, 0.85f, 0.32f, 1.0f), PanelX + 14.0f, CursorY, ResolveHudFont(false), 0.95f, false);
	CursorY += 28.0f;

	const Battleship::BattleshipGameLogic* GameLogic = InSubsystem ? InSubsystem->GetGameLogic() : nullptr;
	const uint8 LocalSlot = static_cast<uint8>(InSubsystem ? InSubsystem->GetLocalSlot() : 0);
	int32 DeployedCount = 0;
	bool bCommitted = false;

	if (GameLogic)
	{
		const Battleship::BattleshipBoard& OwnBoard = (GameLogic->GetRuleMode() == Battleship::EGameRuleMode::SharedOceanArena)
			? GameLogic->GetSharedBoard()
			: GameLogic->GetIndividualBoard(LocalSlot);
		const std::vector<Battleship::ShipInstance> OwnedShips = OwnBoard.GetPlayerShips(LocalSlot);
		for (const Battleship::ShipInstance& Vessel : OwnedShips)
		{
			if (Vessel.placed)
			{
				++DeployedCount;
			}
		}
		bCommitted = GameLogic->GetPlayer(LocalSlot).placementDone;
	}

	const FString StatusSummary = FString::Printf(
		TEXT("Vessels Placed: %d / %d  |  %s"),
		DeployedCount,
		Battleship::FLEET_SHIP_COUNT,
		bCommitted ? TEXT("COMMITTED") : TEXT("DEPLOYING"));
	DrawText(StatusSummary, FLinearColor(0.80f, 0.94f, 1.0f, 1.0f), PanelX + 14.0f, CursorY, ResolveHudFont(false), 0.86f, false);
	CursorY += 28.0f;

	for (int32 ShipIdx = 0; ShipIdx < Battleship::FLEET_SHIP_COUNT; ++ShipIdx)
	{
		const Battleship::EShipType VesselType = static_cast<Battleship::EShipType>(ShipIdx);
		const FString ShipLabel = FString::Printf(
			TEXT("%s (%d cells)"),
			UTF8_TO_TCHAR(Battleship::GetShipName(VesselType)),
			Battleship::GetShipLength(VesselType));
		const bool bSelected = (HudSelectedShipTypeIndex == ShipIdx);
		const FLinearColor ShipFill = bSelected ? FLinearColor(0.14f, 0.42f, 0.58f, 0.96f) : BtnFill;
		DrawInteractiveButton(
			*FString::Printf(TEXT("Placement_Ship_%d"), ShipIdx),
			ShipLabel,
			PanelX + 16.0f,
			CursorY,
			PanelW - 32.0f,
			30.0f,
			ShipFill,
			BtnBorder,
			FLinearColor::White,
			0.84f);
		CursorY += 35.0f;
	}

	CursorY += 6.0f;
	DrawInteractiveButton(
		TEXT("Placement_AutoPlace"),
		TEXT("Auto-Place Fleet"),
		PanelX + 16.0f,
		CursorY,
		PanelW - 32.0f,
		36.0f,
		BtnFill,
		BtnBorder);
	CursorY += 42.0f;

	const FString RotateLabel = bHudPlacementVertical
		? TEXT("Rotate Vessel: VERTICAL")
		: TEXT("Rotate Vessel: HORIZONTAL");
	DrawInteractiveButton(
		TEXT("Placement_RotateVessel"),
		RotateLabel,
		PanelX + 16.0f,
		CursorY,
		PanelW - 32.0f,
		36.0f,
		BtnFill,
		BtnBorder);
	CursorY += 42.0f;

	DrawInteractiveButton(
		TEXT("Placement_ClearFleet"),
		TEXT("Clear Fleet"),
		PanelX + 16.0f,
		CursorY,
		(PanelW - 40.0f) * 0.48f,
		38.0f,
		FLinearColor(0.36f, 0.14f, 0.12f, 0.95f),
		FLinearColor(0.88f, 0.36f, 0.32f, 1.0f),
		FLinearColor::White,
		0.86f);

	DrawInteractiveButton(
		TEXT("Placement_ConfirmFleet"),
		TEXT("Confirm Fleet"),
		PanelX + 24.0f + (PanelW - 40.0f) * 0.48f,
		CursorY,
		(PanelW - 40.0f) * 0.52f,
		38.0f,
		FLinearColor(0.12f, 0.44f, 0.24f, 0.96f),
		FLinearColor(0.42f, 0.95f, 0.56f, 1.0f),
		FLinearColor::White,
		0.86f);
}

void ABattleshipHUD::DrawBattlePanel(UBattleshipP2PSubsystem* InSubsystem, float InScreenW, float InScreenH)
{
	const Battleship::BattleshipGameLogic* GameLogic = InSubsystem ? InSubsystem->GetGameLogic() : nullptr;
	const int32 LocalSlot = InSubsystem ? InSubsystem->GetLocalSlot() : 0;
	const int32 ActiveTurnSlot = InSubsystem ? InSubsystem->GetActiveTurnSlot() : 0;
	const int32 SalvoRemaining = InSubsystem ? InSubsystem->GetShotsRemainingInTurn() : 1;
	const bool bLocalTurn = InSubsystem ? InSubsystem->IsLocalPlayersTurn() : false;

	const float TabBarY = 72.0f;
	const float AvailableW = InScreenW - 32.0f;
	const float TabGap = 6.0f;
	const float TabW = (AvailableW - TabGap * static_cast<float>(Battleship::MAX_PLAYERS - 1)) / static_cast<float>(Battleship::MAX_PLAYERS);
	const float TabH = 44.0f;

	for (int32 SlotIdx = 0; SlotIdx < Battleship::MAX_PLAYERS; ++SlotIdx)
	{
		const float TabX = 16.0f + static_cast<float>(SlotIdx) * (TabW + TabGap);
		const Battleship::PlayerSlotInfo* Info = GameLogic ? &GameLogic->GetPlayer(static_cast<uint8>(SlotIdx)) : nullptr;
		const bool bOccupied = Info && Info->occupied;
		const bool bEliminated = Info && Info->eliminated;
		const bool bIsSelectedTarget = (SlotIdx == HudSelectedTargetSlot && SlotIdx != LocalSlot);
		const bool bIsTurnOwner = (SlotIdx == ActiveTurnSlot);

		FLinearColor FillTint(0.03f, 0.08f, 0.14f, 0.72f);
		FLinearColor BorderTint(0.20f, 0.42f, 0.62f, 0.85f);
		if (bOccupied)
		{
			if (bEliminated)
			{
				FillTint = FLinearColor(0.20f, 0.07f, 0.07f, 0.85f);
				BorderTint = FLinearColor(0.65f, 0.20f, 0.20f, 0.90f);
			}
			else if (bIsSelectedTarget)
			{
				FillTint = FLinearColor(0.42f, 0.18f, 0.08f, 0.94f);
				BorderTint = FLinearColor(1.0f, 0.65f, 0.18f, 1.0f);
			}
			else if (SlotIdx == LocalSlot)
			{
				FillTint = FLinearColor(0.08f, 0.28f, 0.44f, 0.92f);
				BorderTint = FLinearColor(0.35f, 0.82f, 1.0f, 1.0f);
			}
			else
			{
				FillTint = FLinearColor(0.06f, 0.18f, 0.30f, 0.90f);
			}

			if (bIsTurnOwner)
			{
				BorderTint = FLinearColor(0.35f, 0.98f, 0.48f, 1.0f);
			}
		}

		FString TabLabel;
		if (bOccupied)
		{
			const FString ShortName = FString(UTF8_TO_TCHAR(Info->playerName)).Left(10);
			TabLabel = FString::Printf(
				TEXT("#%d %s [%d]"),
				SlotIdx + 1,
				*ShortName,
				static_cast<int32>(Info->shipsRemaining));
		}
		else
		{
			TabLabel = FString::Printf(TEXT("#%d ---"), SlotIdx + 1);
		}

		DrawInteractiveButton(
			*FString::Printf(TEXT("TargetSlot_%d"), SlotIdx),
			TabLabel,
			TabX,
			TabBarY,
			TabW,
			TabH,
			FillTint,
			BorderTint,
			bOccupied ? FLinearColor::White : FLinearColor(0.50f, 0.58f, 0.66f, 1.0f),
			0.78f);
	}

	const float TurnBoxW = 420.0f;
	const float TurnBoxX = (InScreenW - TurnBoxW) * 0.5f;
	const float TurnBoxY = 124.0f;
	const FLinearColor TurnBg = bLocalTurn
		? FLinearColor(0.08f, 0.34f, 0.18f, 0.90f)
		: FLinearColor(0.04f, 0.11f, 0.20f, 0.86f);
	const FLinearColor TurnBorder = bLocalTurn
		? FLinearColor(0.36f, 0.96f, 0.52f, 1.0f)
		: FLinearColor(0.25f, 0.55f, 0.80f, 0.92f);
	DrawPanelFrame(TurnBoxX, TurnBoxY, TurnBoxW, 46.0f, TurnBg, TurnBorder);

	FString ActiveCommanderName = TEXT("Commander");
	if (GameLogic)
	{
		ActiveCommanderName = UTF8_TO_TCHAR(GameLogic->GetPlayer(static_cast<uint8>(ActiveTurnSlot)).playerName);
	}
	const FString TurnHeadline = bLocalTurn
		? FString::Printf(TEXT("YOUR TURN  |  Salvo Shots: %d"), SalvoRemaining)
		: FString::Printf(TEXT("Turn: %s (#%d)  |  Salvo Shots: %d"), *ActiveCommanderName, ActiveTurnSlot + 1, SalvoRemaining);
	DrawText(TurnHeadline, FLinearColor::White, TurnBoxX + 18.0f, TurnBoxY + 13.0f, ResolveHudFont(false), 0.92f, false);

	const float FeedW = 360.0f;
	const float FeedH = 210.0f;
	const float FeedX = InScreenW - FeedW - 16.0f;
	const float FeedY = InScreenH - FeedH - 16.0f;
	DrawPanelFrame(FeedX, FeedY, FeedW, FeedH, FLinearColor(0.02f, 0.06f, 0.12f, 0.84f), FLinearColor(0.22f, 0.54f, 0.78f, 0.92f));
	DrawText(TEXT("RECENT SALVO FEED"), FLinearColor(0.95f, 0.82f, 0.28f, 1.0f), FeedX + 12.0f, FeedY + 10.0f, ResolveHudFont(false), 0.88f, false);

	float FeedRowY = FeedY + 34.0f;
	if (GameLogic)
	{
		const std::vector<Battleship::ShotRecord>& History = GameLogic->GetShotHistory();
		const int32 TotalShots = static_cast<int32>(History.size());
		const int32 StartIdx = FMath::Max(0, TotalShots - 5);
		for (int32 ShotIdx = TotalShots - 1; ShotIdx >= StartIdx; --ShotIdx)
		{
			const Battleship::ShotRecord& Entry = History[static_cast<size_t>(ShotIdx)];
			const FString ShooterName = FString(UTF8_TO_TCHAR(GameLogic->GetPlayer(Entry.shooterSlot).playerName)).Left(10);
			const FString LineStr = FString::Printf(
				TEXT("%s -> #%d (%s): %s"),
				*ShooterName,
				static_cast<int32>(Entry.targetSlot) + 1,
				*FormatGridLabel(Entry.coord),
				*FormatOutcomeLabel(Entry));
			const FLinearColor EntryColor = (Entry.outcome == Battleship::EShotOutcome::Miss)
				? FLinearColor(0.68f, 0.84f, 0.96f, 1.0f)
				: FLinearColor(1.0f, 0.58f, 0.24f, 1.0f);
			DrawText(LineStr, EntryColor, FeedX + 12.0f, FeedRowY, ResolveHudFont(false), 0.78f, false);
			FeedRowY += 22.0f;
		}
	}

	for (int32 CustomIdx = CustomCombatFeedLines.Num() - 1; CustomIdx >= 0 && FeedRowY < (FeedY + FeedH - 22.0f); --CustomIdx)
	{
		DrawText(CustomCombatFeedLines[CustomIdx], FLinearColor(0.85f, 0.92f, 0.68f, 1.0f), FeedX + 12.0f, FeedRowY, ResolveHudFont(false), 0.78f, false);
		FeedRowY += 20.0f;
	}

	const float ChatW = 380.0f;
	const float ChatH = 210.0f;
	const float ChatX = 16.0f;
	const float ChatY = InScreenH - ChatH - 16.0f;
	DrawPanelFrame(ChatX, ChatY, ChatW, ChatH, FLinearColor(0.02f, 0.06f, 0.12f, 0.84f), FLinearColor(0.22f, 0.54f, 0.78f, 0.92f));
	DrawText(TEXT("P2P FLEET COMMS"), FLinearColor(0.95f, 0.82f, 0.28f, 1.0f), ChatX + 12.0f, ChatY + 10.0f, ResolveHudFont(false), 0.88f, false);

	float ChatRowY = ChatY + 34.0f;
	if (GameLogic)
	{
		const std::vector<Battleship::ChatEntry>& ChatLog = GameLogic->GetChatLog();
		const int32 TotalMsgs = static_cast<int32>(ChatLog.size());
		const int32 FirstMsg = FMath::Max(0, TotalMsgs - 5);
		for (int32 MsgIdx = FirstMsg; MsgIdx < TotalMsgs; ++MsgIdx)
		{
			const Battleship::ChatEntry& Msg = ChatLog[static_cast<size_t>(MsgIdx)];
			const FString Sender = UTF8_TO_TCHAR(Msg.senderName.c_str());
			const FString Body = UTF8_TO_TCHAR(Msg.text.c_str());
			DrawText(
				FString::Printf(TEXT("[%s]: %s"), *Sender.Left(12), *Body.Left(38)),
				FLinearColor(0.84f, 0.94f, 1.0f, 1.0f),
				ChatX + 12.0f,
				ChatRowY,
				ResolveHudFont(false),
				0.78f,
				false);
			ChatRowY += 22.0f;
		}
	}

	const float QuickBtnY = ChatY + ChatH - 36.0f;
	const float QuickBtnW = 112.0f;
	DrawInteractiveButton(TEXT("ChatQuick_0"), TEXT("Salvo Ready!"), ChatX + 10.0f, QuickBtnY, QuickBtnW, 26.0f, FLinearColor(0.07f, 0.22f, 0.36f, 0.95f), FLinearColor(0.32f, 0.72f, 0.95f, 1.0f), FLinearColor::White, 0.74f);
	DrawInteractiveButton(TEXT("ChatQuick_1"), TEXT("Direct Hit!"), ChatX + 130.0f, QuickBtnY, QuickBtnW, 26.0f, FLinearColor(0.07f, 0.22f, 0.36f, 0.95f), FLinearColor(0.32f, 0.72f, 0.95f, 1.0f), FLinearColor::White, 0.74f);
	DrawInteractiveButton(TEXT("ChatQuick_2"), TEXT("Good Match!"), ChatX + 250.0f, QuickBtnY, QuickBtnW, 26.0f, FLinearColor(0.07f, 0.22f, 0.36f, 0.95f), FLinearColor(0.32f, 0.72f, 0.95f, 1.0f), FLinearColor::White, 0.74f);

	const float CamBarX = InScreenW - 308.0f;
	const float CamBarY = 126.0f;
	const TCHAR* CamLabels[4] = { TEXT("Cam 60"), TEXT("Cam 75"), TEXT("Cam 90"), TEXT("Cam 100") };
	for (int32 CamIdx = 0; CamIdx < 4; ++CamIdx)
	{
		const bool bActiveCam = (ActiveCameraPresetIndex == CamIdx);
		DrawInteractiveButton(
			*FString::Printf(TEXT("CamPreset_%d"), CamIdx),
			CamLabels[CamIdx],
			CamBarX + static_cast<float>(CamIdx) * 74.0f,
			CamBarY,
			68.0f,
			28.0f,
			bActiveCam ? FLinearColor(0.16f, 0.44f, 0.62f, 0.95f) : FLinearColor(0.06f, 0.16f, 0.28f, 0.90f),
			FLinearColor(0.30f, 0.68f, 0.92f, 0.95f),
			FLinearColor::White,
			0.74f);
	}

	if (!PendingPeerMacroCommand.IsEmpty())
	{
		DrawInteractiveButton(
			TEXT("Battle_RunQuickMacro"),
			TEXT("Run Shared Macro"),
			CamBarX + 128.0f,
			CamBarY + 34.0f,
			164.0f,
			26.0f,
			FLinearColor(0.28f, 0.20f, 0.08f, 0.92f),
			FLinearColor(0.90f, 0.70f, 0.25f, 0.95f),
			FLinearColor::White,
			0.74f);
	}
}

void ABattleshipHUD::DrawGameOverPanel(UBattleshipP2PSubsystem* InSubsystem, float InScreenW, float InScreenH)
{
	const float PanelW = FMath::Min(760.0f, InScreenW - 64.0f);
	const float PanelH = FMath::Min(480.0f, InScreenH - 120.0f);
	const float PanelX = (InScreenW - PanelW) * 0.5f;
	const float PanelY = (InScreenH - PanelH) * 0.5f;

	DrawPanelFrame(PanelX, PanelY, PanelW, PanelH, FLinearColor(0.02f, 0.06f, 0.13f, 0.94f), FLinearColor(0.38f, 0.78f, 1.0f, 1.0f));

	const Battleship::BattleshipGameLogic* GameLogic = InSubsystem ? InSubsystem->GetGameLogic() : nullptr;
	const int32 WinnerSlot = InSubsystem ? InSubsystem->GetWinnerSlot() : -1;
	const int32 LocalSlot = InSubsystem ? InSubsystem->GetLocalSlot() : 0;

	FString WinnerBanner = TEXT("ENGAGEMENT CONCLUDED");
	FLinearColor BannerColor(0.95f, 0.85f, 0.30f, 1.0f);
	if (GameLogic && WinnerSlot >= 0 && WinnerSlot < Battleship::MAX_PLAYERS)
	{
		const FString WinnerCallsign = UTF8_TO_TCHAR(GameLogic->GetPlayer(static_cast<uint8>(WinnerSlot)).playerName);
		if (WinnerSlot == LocalSlot)
		{
			WinnerBanner = FString::Printf(TEXT("VICTORY! %s COMMANDS THE SEAS"), *WinnerCallsign);
			BannerColor = FLinearColor(0.32f, 0.96f, 0.48f, 1.0f);
		}
		else
		{
			WinnerBanner = FString::Printf(TEXT("DEFEAT  -  %s PREVAILED"), *WinnerCallsign);
			BannerColor = FLinearColor(1.0f, 0.46f, 0.30f, 1.0f);
		}
	}

	DrawText(WinnerBanner, BannerColor, PanelX + 28.0f, PanelY + 22.0f, ResolveHudFont(true), 1.05f, false);
	DrawText(TEXT("COMMANDER SCOREBOARD (2 - 8 PLAYERS)"), FLinearColor(0.75f, 0.90f, 1.0f, 1.0f), PanelX + 28.0f, PanelY + 60.0f, ResolveHudFont(false), 0.92f, false);

	struct FScoreEntry
	{
		int32 Slot = 0;
		const Battleship::PlayerSlotInfo* Info = nullptr;
	};
	TArray<FScoreEntry> Entries;
	if (GameLogic)
	{
		for (int32 SlotIdx = 0; SlotIdx < Battleship::MAX_PLAYERS; ++SlotIdx)
		{
			const Battleship::PlayerSlotInfo& Info = GameLogic->GetPlayer(static_cast<uint8>(SlotIdx));
			if (Info.occupied)
			{
				Entries.Add(FScoreEntry{ SlotIdx, &Info });
			}
		}

		Entries.Sort([WinnerSlot](const FScoreEntry& Left, const FScoreEntry& Right)
		{
			if (Left.Slot == WinnerSlot || Right.Slot == WinnerSlot)
			{
				return Left.Slot == WinnerSlot;
			}
			if (Left.Info->shipsRemaining != Right.Info->shipsRemaining)
			{
				return Left.Info->shipsRemaining > Right.Info->shipsRemaining;
			}
			return Left.Info->hitsScored > Right.Info->hitsScored;
		});
	}

	float RowY = PanelY + 94.0f;
	for (int32 RankIdx = 0; RankIdx < Entries.Num(); ++RankIdx)
	{
		const FScoreEntry& Entry = Entries[RankIdx];
		const FString FormattedRow = FormatCommanderScoreRow(
			RankIdx + 1,
			Entry.Info->playerName,
			static_cast<int32>(Entry.Info->shipsRemaining),
			static_cast<int32>(Entry.Info->hitsScored));

		const FLinearColor RowFill = (Entry.Slot == WinnerSlot)
			? FLinearColor(0.10f, 0.32f, 0.20f, 0.90f)
			: FLinearColor(0.05f, 0.14f, 0.24f, 0.85f);
		DrawPanelFrame(PanelX + 28.0f, RowY, PanelW - 56.0f, 34.0f, RowFill, FLinearColor(0.24f, 0.56f, 0.80f, 0.88f));
		DrawText(FormattedRow, FLinearColor::White, PanelX + 42.0f, RowY + 8.0f, ResolveHudFont(false), 0.88f, false);
		RowY += 40.0f;
	}

	const float ReturnBtnW = 240.0f;
	DrawInteractiveButton(
		TEXT("GameOver_ReturnLobby"),
		TEXT("Return to Lobby"),
		PanelX + (PanelW - ReturnBtnW) * 0.5f,
		PanelY + PanelH - 54.0f,
		ReturnBtnW,
		40.0f,
		FLinearColor(0.10f, 0.34f, 0.54f, 0.96f),
		FLinearColor(0.42f, 0.84f, 1.0f, 1.0f));
}

void ABattleshipHUD::NotifyHitBoxClick(FName BoxName)
{
	Super::NotifyHitBoxClick(BoxName);

	UBattleshipP2PSubsystem* Subsystem = ResolveP2PSubsystem();
	if (!Subsystem)
	{
		return;
	}

	const FString NameStr = BoxName.ToString();

	if (BoxName == TEXT("Lobby_HostMatch"))
	{
		if (Subsystem->HostMatch(SelectedLobbyRuleIndex, DefaultHostPort, LocalCommanderCallsign))
		{
			LastHudBannerNotice = FString::Printf(TEXT("Hosted P2P lobby on UDP port %d."), DefaultHostPort);
		}
		return;
	}

	if (BoxName == TEXT("Lobby_ScanPeers"))
	{
		Subsystem->ScanForSessions();
		LastHudBannerNotice = TEXT("Broadcasted LAN peer discovery query.");
		return;
	}

	if (BoxName == TEXT("Lobby_CycleRule"))
	{
		SelectedLobbyRuleIndex = (SelectedLobbyRuleIndex + 1) % 3;
		if (Subsystem->IsNodeRunning() && Subsystem->IsLobbyLeader())
		{
			Subsystem->SetRuleVariantAndBroadcast(static_cast<EBattleshipRuleVariant>(SelectedLobbyRuleIndex));
		}
		LastHudBannerNotice = FString::Printf(TEXT("Selected rule variant: %s"), *GetRuleDisplayTitle(SelectedLobbyRuleIndex));
		return;
	}

	if (BoxName == TEXT("Lobby_AddBot"))
	{
		if (!Subsystem->IsNodeRunning())
		{
			Subsystem->HostMatch(SelectedLobbyRuleIndex, DefaultHostPort, LocalCommanderCallsign);
		}
		if (Subsystem->AddBot())
		{
			LastHudBannerNotice = TEXT("Added AI Commander to lobby roster.");
		}
		return;
	}

	if (BoxName == TEXT("Lobby_ToggleReady"))
	{
		if (!Subsystem->IsNodeRunning())
		{
			Subsystem->HostMatch(SelectedLobbyRuleIndex, DefaultHostPort, LocalCommanderCallsign);
		}
		Subsystem->ToggleLocalReady();
		return;
	}

	if (BoxName == TEXT("Lobby_StartMatch"))
	{
		if (!Subsystem->IsNodeRunning())
		{
			Subsystem->HostMatch(SelectedLobbyRuleIndex, DefaultHostPort, LocalCommanderCallsign);
			Subsystem->AddBot();
		}
		Subsystem->SetLocalPlayerReady(true);
		if (Subsystem->RequestStartMatch())
		{
			LastHudBannerNotice = TEXT("Fleet deployment phase initiated.");
			SyncWorldBoardActors(HudSelectedTargetSlot);
		}
		return;
	}

	if (NameStr.StartsWith(TEXT("Lobby_JoinSession_")))
	{
		const int32 SessionIdx = FCString::Atoi(*NameStr.Mid(18));
		if (Subsystem->JoinDiscoveredSession(SessionIdx, LocalCommanderCallsign))
		{
			LastHudBannerNotice = FString::Printf(TEXT("Joined discovered LAN session #%d."), SessionIdx + 1);
		}
		return;
	}

	if (NameStr.StartsWith(TEXT("Placement_Ship_")))
	{
		HudSelectedShipTypeIndex = FMath::Clamp(FCString::Atoi(*NameStr.Mid(15)), 0, Battleship::FLEET_SHIP_COUNT - 1);
		return;
	}

	if (BoxName == TEXT("Placement_AutoPlace"))
	{
		if (Subsystem->AutoPlaceLocalFleet())
		{
			LastHudBannerNotice = TEXT("Auto-deployed local 5-ship fleet.");
			SyncWorldBoardActors(HudSelectedTargetSlot);
		}
		return;
	}

	if (BoxName == TEXT("Placement_RotateVessel"))
	{
		bHudPlacementVertical = !bHudPlacementVertical;
		return;
	}

	if (BoxName == TEXT("Placement_ClearFleet"))
	{
		Subsystem->ClearLocalFleet();
		LastHudBannerNotice = TEXT("Cleared local fleet placement.");
		SyncWorldBoardActors(HudSelectedTargetSlot);
		return;
	}

	if (BoxName == TEXT("Placement_ConfirmFleet"))
	{
		if (Subsystem->ConfirmFleetPlacement())
		{
			LastHudBannerNotice = TEXT("Fleet placement locked and transmitted to peers.");
			SyncWorldBoardActors(HudSelectedTargetSlot);
		}
		else
		{
			LastHudBannerNotice = TEXT("Deploy all 5 vessels before confirming fleet.");
		}
		return;
	}

	if (NameStr.StartsWith(TEXT("TargetSlot_")))
	{
		const int32 RequestedSlot = FCString::Atoi(*NameStr.Mid(11));
		SetHudSelectedTargetSlot(RequestedSlot);
		return;
	}

	if (NameStr.StartsWith(TEXT("CamPreset_")))
	{
		const int32 PresetIdx = FCString::Atoi(*NameStr.Mid(10));
		ExecuteAllowedCameraPreset(PresetIdx);
		return;
	}

	if (BoxName == TEXT("ChatQuick_0"))
	{
		Subsystem->SendChatMessage(TEXT("Salvo ready on target coordinates!"));
		return;
	}
	if (BoxName == TEXT("ChatQuick_1"))
	{
		Subsystem->SendChatMessage(TEXT("Direct hit confirmed!"));
		return;
	}
	if (BoxName == TEXT("ChatQuick_2"))
	{
		Subsystem->SendChatMessage(TEXT("Well fought, Commanders!"));
		return;
	}

	if (BoxName == TEXT("Battle_RunQuickMacro"))
	{
		if (!PendingPeerMacroCommand.IsEmpty())
		{
			DispatchHudQuickMacro(PendingPeerMacroCommand);
		}
		return;
	}

	if (BoxName == TEXT("GameOver_ReturnLobby"))
	{
		Subsystem->HostMatch(SelectedLobbyRuleIndex, DefaultHostPort, LocalCommanderCallsign);
		LastHudBannerNotice = TEXT("Returned to P2P naval lobby.");
		SyncWorldBoardActors(HudSelectedTargetSlot);
		return;
	}
}

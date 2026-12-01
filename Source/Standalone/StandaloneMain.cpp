#include "AudioSystem.h"
#include "D3D11Renderer.h"
#include "MeshLoader.h"
#include "BattleshipGameLogic.h"
#include "ProfileAndConfig.h"
#include "P2PPeerNode.h"

#include <windows.h>
#include <windowsx.h>

#ifdef PlaySound
#undef PlaySound
#endif
#ifdef DrawText
#undef DrawText
#endif

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace
{

using namespace Battleship;

enum class ETextFocus : uint8_t
{
    None = 0,
    Callsign = 1,
    JoinEndpoint = 2,
    ChatInput = 3
};

struct WindowInputState
{
    int width = 1360;
    int height = 820;
    int mouseX = 0;
    int mouseY = 0;
    bool leftPressedEdge = false;
    bool rightDown = false;
    bool rightPressedEdge = false;
    bool rightReleasedQuick = false;
    int rightDownStartX = 0;
    int rightDownStartY = 0;
    int lastDragX = 0;
    int lastDragY = 0;
    int dragDeltaX = 0;
    int dragDeltaY = 0;
    int wheelSteps = 0;
    bool quitRequested = false;

    std::vector<WPARAM> keyPresses;
    std::string typedChars;
    D3D11Renderer* rendererPtr = nullptr;
};

LRESULT CALLBACK BattleshipWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    auto* state = reinterpret_cast<WindowInputState*>(GetWindowLongPtrA(hwnd, GWLP_USERDATA));

    switch (msg)
    {
    case WM_CREATE:
    {
        auto* cs = reinterpret_cast<CREATESTRUCTA*>(lParam);
        SetWindowLongPtrA(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
        return 0;
    }

    case WM_SIZE:
        if (state && wParam != SIZE_MINIMIZED)
        {
            state->width = static_cast<int>(LOWORD(lParam));
            state->height = static_cast<int>(HIWORD(lParam));
            if (state->rendererPtr)
            {
                state->rendererPtr->Resize(state->width, state->height);
            }
        }
        return 0;

    case WM_MOUSEMOVE:
        if (state)
        {
            int mx = GET_X_LPARAM(lParam);
            int my = GET_Y_LPARAM(lParam);
            if (state->rightDown)
            {
                state->dragDeltaX += (mx - state->lastDragX);
                state->dragDeltaY += (my - state->lastDragY);
            }
            state->lastDragX = mx;
            state->lastDragY = my;
            state->mouseX = mx;
            state->mouseY = my;
        }
        return 0;

    case WM_LBUTTONDOWN:
        if (state)
        {
            state->mouseX = GET_X_LPARAM(lParam);
            state->mouseY = GET_Y_LPARAM(lParam);
            state->leftPressedEdge = true;
        }
        return 0;

    case WM_RBUTTONDOWN:
        if (state)
        {
            state->mouseX = GET_X_LPARAM(lParam);
            state->mouseY = GET_Y_LPARAM(lParam);
            state->rightDown = true;
            state->rightPressedEdge = true;
            state->rightDownStartX = state->mouseX;
            state->rightDownStartY = state->mouseY;
            state->lastDragX = state->mouseX;
            state->lastDragY = state->mouseY;
            SetCapture(hwnd);
        }
        return 0;

    case WM_RBUTTONUP:
        if (state)
        {
            int rx = GET_X_LPARAM(lParam);
            int ry = GET_Y_LPARAM(lParam);
            int dx = std::abs(rx - state->rightDownStartX);
            int dy = std::abs(ry - state->rightDownStartY);
            if (state->rightDown && dx <= 6 && dy <= 6)
            {
                state->rightReleasedQuick = true;
            }
            state->rightDown = false;
            ReleaseCapture();
        }
        return 0;

    case WM_MOUSEWHEEL:
        if (state)
        {
            state->wheelSteps += GET_WHEEL_DELTA_WPARAM(wParam) / WHEEL_DELTA;
        }
        return 0;

    case WM_KEYDOWN:
        if (state)
        {
            state->keyPresses.push_back(wParam);
        }
        return 0;

    case WM_CHAR:
        if (state)
        {
            if (wParam >= 32 && wParam <= 126)
            {
                state->typedChars.push_back(static_cast<char>(wParam));
            }
        }
        return 0;

    case WM_CLOSE:
    case WM_DESTROY:
        if (state)
        {
            state->quitRequested = true;
        }
        PostQuitMessage(0);
        return 0;

    default:
        break;
    }

    return DefWindowProcA(hwnd, msg, wParam, lParam);
}

bool PointInRect(int px, int py, float x, float y, float w, float h)
{
    return static_cast<float>(px) >= x && static_cast<float>(px) <= (x + w) &&
           static_cast<float>(py) >= y && static_cast<float>(py) <= (y + h);
}

bool ParseEndpointString(const std::string& input, std::string& outIp, uint16_t& outPort)
{
    std::string trimmed = input;
    while (!trimmed.empty() && trimmed.front() == ' ') trimmed.erase(trimmed.begin());
    while (!trimmed.empty() && trimmed.back() == ' ') trimmed.pop_back();
    if (trimmed.empty())
    {
        return false;
    }

    size_t colon = trimmed.rfind(':');
    if (colon == std::string::npos)
    {
        outIp = trimmed;
        outPort = DEFAULT_P2P_PORT;
        return true;
    }

    outIp = trimmed.substr(0, colon);
    int parsedPort = std::atoi(trimmed.substr(colon + 1).c_str());
    if (outIp.empty() || parsedPort <= 0 || parsedPort > 65535)
    {
        return false;
    }
    outPort = static_cast<uint16_t>(parsedPort);
    return true;
}

std::string FormatCoordLabel(GridCoord c)
{
    char buf[16]{};
    if (c.x >= 0 && c.x < 26)
    {
        std::snprintf(buf, sizeof(buf), "%c%d", static_cast<char>('A' + c.x), c.y + 1);
    }
    else
    {
        std::snprintf(buf, sizeof(buf), "(%d,%d)", c.x, c.y);
    }
    return std::string(buf);
}

const char* OutcomeLabel(EShotOutcome outcome)
{
    switch (outcome)
    {
    case EShotOutcome::Miss:             return "MISS";
    case EShotOutcome::Hit:              return "HIT!";
    case EShotOutcome::Sunk:             return "SUNK SHIP!";
    case EShotOutcome::PlayerEliminated: return "ELIMINATED PLAYER!";
    default:                             return "SHOT";
    }
}

struct CliOptions
{
    uint16_t port = DEFAULT_P2P_PORT;
    std::string callsign = "Commander";
    bool autoHost = false;
    bool autoJoin = false;
    std::string joinArg;
    EGameRuleMode mode = EGameRuleMode::IndividualClassic;
    int botCount = 0;
    bool smokeTest = false;
};

CliOptions ParseCommandLineArgs(int argc, char** argv)
{
    CliOptions opts;
    for (int i = 1; i < argc; ++i)
    {
        std::string arg = argv[i];
        if (arg == "--port" && i + 1 < argc)
        {
            int p = std::atoi(argv[++i]);
            if (p >= 0 && p <= 65535)
            {
                opts.port = static_cast<uint16_t>(p);
            }
        }
        else if (arg == "--name" && i + 1 < argc)
        {
            opts.callsign = argv[++i];
            if (opts.callsign.size() > 32)
            {
                opts.callsign.resize(32);
            }
        }
        else if (arg == "--host")
        {
            opts.autoHost = true;
        }
        else if (arg == "--join" && i + 1 < argc)
        {
            opts.autoJoin = true;
            opts.joinArg = argv[++i];
        }
        else if (arg == "--mode" && i + 1 < argc)
        {
            std::string m = argv[++i];
            if (m == "salvo")
            {
                opts.mode = EGameRuleMode::IndividualSalvo;
            }
            else if (m == "arena")
            {
                opts.mode = EGameRuleMode::SharedOceanArena;
            }
            else
            {
                opts.mode = EGameRuleMode::IndividualClassic;
            }
        }
        else if (arg == "--bots" && i + 1 < argc)
        {
            opts.botCount = std::max(0, std::min(7, std::atoi(argv[++i])));
        }
        else if (arg == "--smoke-test")
        {
            opts.smokeTest = true;
        }
    }
    return opts;
}

class StandaloneApp
{
public:
    StandaloneApp(HWND hwnd, WindowInputState& input, const CliOptions& opts)
        : hwnd_(hwnd)
        , input_(input)
        , opts_(opts)
        , callsignText_(opts.callsign)
        , joinEndpointText_(opts.joinArg.empty() ? "127.0.0.1:27777" : opts.joinArg)
        , selectedRuleMode_(opts.mode)
    {
    }

    bool Initialize()
    {
        if (!renderer_.Initialize(hwnd_, input_.width, input_.height))
        {
            std::fprintf(stderr, "[BattleshipStandalone] Failed to initialize D3D11 renderer.\n");
            return false;
        }
        input_.rendererPtr = &renderer_;

        audio_.Initialize();
        audio_.StartAmbientLoop(0.24f);

        node_.SetStatusCallback([this](const std::string& msg) {
            PushBattleLog("[Net] " + msg);
            statusBanner_ = msg;
        });

        node_.SetSoundCueCallback([this](ESoundCue cue) {
            audio_.PlayCue(cue);
        });

        node_.SetShotEventCallback([this](const ShotRecord& rec) {
            HandleShotVisualAndLog(rec);
        });

        bool started = false;
        for (uint16_t attempt = 0; attempt < 16; ++attempt)
        {
            uint16_t candidatePort = static_cast<uint16_t>(opts_.port + attempt);
            if (node_.StartNode(candidatePort, callsignText_))
            {
                started = true;
                break;
            }
        }
        if (!started)
        {
            std::fprintf(stderr, "[BattleshipStandalone] Failed to bind UDP P2P socket near port %u.\n", opts_.port);
            return false;
        }

        if (opts_.smokeTest)
        {
            SetupSmokeTestMatch();
        }
        else if (opts_.autoJoin)
        {
            std::string ip;
            uint16_t port = DEFAULT_P2P_PORT;
            if (ParseEndpointString(opts_.joinArg, ip, port))
            {
                node_.JoinPeer(ip, port);
            }
        }
        else
        {
            node_.HostNewLobby(selectedRuleMode_, callsignText_ + "'s Naval Lobby");
            for (int b = 0; b < opts_.botCount; ++b)
            {
                node_.AddBotOpponent();
            }
        }

        lastPhase_ = node_.GetGame().GetPhase();
        lastMode_ = node_.GetGame().GetRuleMode();
        renderer_.ResetCameraForMode(lastMode_, lastPhase_, node_.GetGame().GetSharedBoard().GetWidth());
        EnsureValidTargetSelection();

        return true;
    }

    int RunSmokeTestLoop()
    {
        std::printf("[SmokeTest] D3D11 Adapter: %s | Bound UDP Port: %u | Audio Device: %s\n",
            renderer_.IsUsingWarpAdapter() ? "WARP Software" : "Hardware GPU",
            static_cast<unsigned>(node_.GetListenPort()),
            audio_.IsDeviceAvailable() ? "Active" : "Headless Silent Fallback");

        Vec3 leftCenter = D3D11Renderer::GetLeftBoardCenter();
        Vec3 rightCenter = D3D11Renderer::GetRightBoardCenter();

        ShotRecord hitShot{};
        hitShot.shooterSlot = node_.GetLocalSlot();
        hitShot.targetSlot = selectedTargetSlot_;
        hitShot.coord = {4, 4};
        hitShot.outcome = EShotOutcome::Hit;
        renderer_.TriggerShotAnimation(hitShot, rightCenter, STANDARD_GRID_SIZE, STANDARD_GRID_SIZE, leftCenter);

        ShotRecord missShot{};
        missShot.shooterSlot = selectedTargetSlot_;
        missShot.targetSlot = node_.GetLocalSlot();
        missShot.coord = {2, 6};
        missShot.outcome = EShotOutcome::Miss;
        renderer_.TriggerShotAnimation(missShot, leftCenter, STANDARD_GRID_SIZE, STANDARD_GRID_SIZE, rightCenter);

        renderer_.TriggerExplosionEffect(D3D11Renderer::GridCellToWorld(rightCenter, 10, 10, {5, 5}, 0.1f), 1.15f);
        renderer_.TriggerSplashEffect(D3D11Renderer::GridCellToWorld(leftCenter, 10, 10, {7, 3}, 0.0f));
        renderer_.TriggerDemoSinkingShip(D3D11Renderer::GridCellToWorld(rightCenter, 10, 10, {3, 2}, 0.0f), EShipType::Battleship, EOrientation::Horizontal);

        audio_.PlayCue(ESoundCue::CannonFire);
        audio_.PlayCue(ESoundCue::ExplosionHit);
        audio_.PlayCue(ESoundCue::WaterSplash);
        audio_.PlayCue(ESoundCue::ShipSinking);

        constexpr int SMOKE_FRAMES = 48;
        for (int frame = 0; frame < SMOKE_FRAMES; ++frame)
        {
            PumpWin32Messages();
            if (input_.quitRequested)
            {
                break;
            }

            if (frame == 18)
            {
                uint8_t botTarget = selectedTargetSlot_;
                GridCoord fireCell{frame % 10, (frame / 2) % 10};
                node_.SendFireShot(botTarget, fireCell);
            }

            TickFrame(0.05f, false);
            if (!lastPresentSucceeded_)
            {
                std::fprintf(stderr, "[SmokeTest] D3D11 Present failed on frame %d.\n", frame);
                return 1;
            }
        }

        std::printf("[SmokeTest] Completed %d 3D frames cleanly (Battleship 3D + Shaders + Animations + Audio + P2P).\n", SMOKE_FRAMES);
        return 0;
    }

    int RunInteractiveLoop()
    {
        auto prevTime = std::chrono::steady_clock::now();

        while (!input_.quitRequested)
        {
            PumpWin32Messages();
            if (input_.quitRequested)
            {
                break;
            }

            auto now = std::chrono::steady_clock::now();
            float dt = std::chrono::duration<float>(now - prevTime).count();
            prevTime = now;
            dt = std::max(0.001f, std::min(0.1f, dt));

            TickFrame(dt, true);
        }

        return 0;
    }

    void Shutdown()
    {
        input_.rendererPtr = nullptr;
        node_.StopNode();
        audio_.Shutdown();
        renderer_.Shutdown();
    }

private:
    void SetupSmokeTestMatch()
    {
        node_.HostNewLobby(selectedRuleMode_, "CI SmokeTest Arena");
        for (int i = 0; i < 3; ++i)
        {
            node_.AddBotOpponent();
        }
        node_.SetLocalReady(true);
        if (!node_.RequestStartMatch())
        {
            node_.GetGame().StartPlacementPhase();
        }

        BattleshipGameLogic& game = node_.GetGame();
        uint8_t localSlot = node_.GetLocalSlot();
        game.AutoPlaceForPlayer(localSlot, 0x12345678u);
        node_.SubmitLocalFleetPlacement();

        for (uint8_t s = 0; s < MAX_PLAYERS; ++s)
        {
            const PlayerSlotInfo& p = game.GetPlayer(s);
            if (p.occupied && !p.placementDone)
            {
                game.AutoPlaceForPlayer(s, 0x9E3779B9u + s * 101u);
                game.MarkPlacementComplete(s);
            }
        }
        if (game.GetPhase() != EMatchPhase::Battle)
        {
            game.TryBeginBattlePhase();
        }

        EnsureValidTargetSelection();
    }

    void PumpWin32Messages()
    {
        input_.leftPressedEdge = false;
        input_.rightPressedEdge = false;
        input_.rightReleasedQuick = false;
        input_.dragDeltaX = 0;
        input_.dragDeltaY = 0;
        input_.wheelSteps = 0;
        input_.keyPresses.clear();
        input_.typedChars.clear();

        MSG msg{};
        while (PeekMessageA(&msg, nullptr, 0, 0, PM_REMOVE))
        {
            if (msg.message == WM_QUIT)
            {
                input_.quitRequested = true;
            }
            TranslateMessage(&msg);
            DispatchMessageA(&msg);
        }
    }

    void PushBattleLog(const std::string& entry)
    {
        battleLog_.push_back(entry);
        if (battleLog_.size() > 32)
        {
            battleLog_.erase(battleLog_.begin());
        }
    }

    void HandleShotVisualAndLog(const ShotRecord& rec)
    {
        const BattleshipGameLogic& game = node_.GetGame();
        uint8_t localSlot = node_.GetLocalSlot();

        const char* shooterName = game.GetPlayer(rec.shooterSlot).playerName;
        const char* targetName = game.GetPlayer(rec.targetSlot).playerName;

        std::string msg = std::string(shooterName[0] ? shooterName : "Peer")
                        + " -> "
                        + (game.GetRuleMode() == EGameRuleMode::SharedOceanArena ? "Arena" : (targetName[0] ? targetName : "Target"))
                        + " " + FormatCoordLabel(rec.coord) + ": " + OutcomeLabel(rec.outcome);
        if (rec.outcome == EShotOutcome::Sunk && rec.sunkShipType < EShipType::Count)
        {
            msg += std::string(" (") + GetShipName(rec.sunkShipType) + ")";
        }
        PushBattleLog(msg);

        audio_.PlayCue(ESoundCue::CannonFire, 0.85f);
        if (rec.outcome == EShotOutcome::Miss)
        {
            audio_.PlayCue(ESoundCue::WaterSplash, 0.90f);
        }
        else if (rec.outcome == EShotOutcome::Sunk || rec.outcome == EShotOutcome::PlayerEliminated)
        {
            audio_.PlayCue(ESoundCue::ExplosionHit, 1.0f);
            audio_.PlayCue(ESoundCue::ShipSinking, 0.95f);
        }
        else if (rec.outcome == EShotOutcome::Hit)
        {
            audio_.PlayCue(ESoundCue::ExplosionHit, 0.95f);
        }

        if (game.GetRuleMode() == EGameRuleMode::SharedOceanArena)
        {
            const BattleshipBoard& sb = game.GetSharedBoard();
            Vec3 launch = {-static_cast<float>(sb.GetWidth()) * 0.45f, 0.8f, -static_cast<float>(sb.GetHeight()) * 0.45f};
            renderer_.TriggerShotAnimation(rec, D3D11Renderer::GetSingleBoardCenter(), sb.GetWidth(), sb.GetHeight(), launch);
        }
        else
        {
            if (rec.targetSlot == localSlot)
            {
                renderer_.TriggerShotAnimation(
                    rec,
                    D3D11Renderer::GetLeftBoardCenter(),
                    STANDARD_GRID_SIZE,
                    STANDARD_GRID_SIZE,
                    D3D11Renderer::GetRightBoardCenter());
            }
            else if (rec.targetSlot == selectedTargetSlot_)
            {
                renderer_.TriggerShotAnimation(
                    rec,
                    D3D11Renderer::GetRightBoardCenter(),
                    STANDARD_GRID_SIZE,
                    STANDARD_GRID_SIZE,
                    D3D11Renderer::GetLeftBoardCenter());
            }
        }
    }

    void EnsureValidTargetSelection()
    {
        const BattleshipGameLogic& game = node_.GetGame();
        uint8_t localSlot = node_.GetLocalSlot();

        const PlayerSlotInfo& cur = game.GetPlayer(selectedTargetSlot_);
        if (selectedTargetSlot_ != localSlot && cur.occupied && !cur.eliminated)
        {
            return;
        }

        for (uint8_t s = 0; s < MAX_PLAYERS; ++s)
        {
            if (s == localSlot)
            {
                continue;
            }
            const PlayerSlotInfo& p = game.GetPlayer(s);
            if (p.occupied && !p.eliminated)
            {
                selectedTargetSlot_ = s;
                return;
            }
        }

        for (uint8_t s = 0; s < MAX_PLAYERS; ++s)
        {
            if (s != localSlot && game.GetPlayer(s).occupied)
            {
                selectedTargetSlot_ = s;
                return;
            }
        }
    }

    void CycleTargetOpponent(int direction)
    {
        const BattleshipGameLogic& game = node_.GetGame();
        uint8_t localSlot = node_.GetLocalSlot();
        for (int step = 1; step <= MAX_PLAYERS; ++step)
        {
            int cand = (static_cast<int>(selectedTargetSlot_) + direction * step + MAX_PLAYERS * 4) % MAX_PLAYERS;
            uint8_t s = static_cast<uint8_t>(cand);
            if (s == localSlot)
            {
                continue;
            }
            const PlayerSlotInfo& p = game.GetPlayer(s);
            if (p.occupied && (!p.eliminated || game.GetPhase() == EMatchPhase::GameOver))
            {
                selectedTargetSlot_ = s;
                return;
            }
        }
    }

    bool IsShipTypePlaced(const BattleshipBoard& board, uint8_t slot, EShipType type) const
    {
        std::vector<ShipInstance> ships = board.GetPlayerShips(slot);
        for (const ShipInstance& s : ships)
        {
            if (s.placed && s.type == type)
            {
                return true;
            }
        }
        return false;
    }

    int FindFirstUnplacedShipIndex() const
    {
        const BattleshipGameLogic& game = node_.GetGame();
        uint8_t localSlot = node_.GetLocalSlot();
        const BattleshipBoard& board = (game.GetRuleMode() == EGameRuleMode::SharedOceanArena)
            ? game.GetSharedBoard()
            : game.GetIndividualBoard(localSlot);

        for (int i = 0; i < FLEET_SHIP_COUNT; ++i)
        {
            if (!IsShipTypePlaced(board, localSlot, static_cast<EShipType>(i)))
            {
                return i;
            }
        }
        return -1;
    }

    void CommitCallsignEdit()
    {
        if (callsignText_.empty())
        {
            callsignText_ = "Commander";
        }
        PlayerSlotInfo& me = node_.GetGame().GetPlayerMutable(node_.GetLocalSlot());
        std::memset(me.playerName, 0, sizeof(me.playerName));
        std::strncpy(me.playerName, callsignText_.c_str(), sizeof(me.playerName) - 1);
    }

    void ProcessTextFocusInput()
    {
        if (textFocus_ == ETextFocus::None)
        {
            return;
        }

        std::string* targetStr = nullptr;
        size_t maxLen = 48;
        if (textFocus_ == ETextFocus::Callsign)
        {
            targetStr = &callsignText_;
            maxLen = 28;
        }
        else if (textFocus_ == ETextFocus::JoinEndpoint)
        {
            targetStr = &joinEndpointText_;
            maxLen = 44;
        }
        else if (textFocus_ == ETextFocus::ChatInput)
        {
            targetStr = &chatDraft_;
            maxLen = 96;
        }

        if (!targetStr)
        {
            return;
        }

        for (char ch : input_.typedChars)
        {
            if (targetStr->size() < maxLen)
            {
                targetStr->push_back(ch);
            }
        }

        for (WPARAM key : input_.keyPresses)
        {
            if (key == VK_BACK && !targetStr->empty())
            {
                targetStr->pop_back();
            }
            else if (key == VK_ESCAPE)
            {
                if (textFocus_ == ETextFocus::Callsign)
                {
                    CommitCallsignEdit();
                }
                textFocus_ = ETextFocus::None;
            }
            else if (key == VK_RETURN)
            {
                if (textFocus_ == ETextFocus::Callsign)
                {
                    CommitCallsignEdit();
                }
                else if (textFocus_ == ETextFocus::JoinEndpoint)
                {
                    std::string ip;
                    uint16_t port = DEFAULT_P2P_PORT;
                    if (ParseEndpointString(joinEndpointText_, ip, port))
                    {
                        node_.JoinPeer(ip, port);
                    }
                }
                else if (textFocus_ == ETextFocus::ChatInput)
                {
                    if (!chatDraft_.empty())
                    {
                        node_.SendChat(chatDraft_);
                        chatDraft_.clear();
                    }
                }
                textFocus_ = ETextFocus::None;
            }
        }
    }

    void ProcessHotkeysAndCamera(float dt, EMatchPhase phase)
    {
        if (phase != EMatchPhase::Lobby)
        {
            if (input_.rightDown && (input_.dragDeltaX != 0 || input_.dragDeltaY != 0))
            {
                renderer_.AdjustCameraOrbit(
                    static_cast<float>(input_.dragDeltaX) * 0.0065f,
                    static_cast<float>(input_.dragDeltaY) * 0.0055f,
                    0.0f);
            }
            if (input_.wheelSteps != 0)
            {
                renderer_.AdjustCameraOrbit(0.0f, 0.0f, -static_cast<float>(input_.wheelSteps) * 1.65f);
            }

            const float arrowSpeed = 1.45f * dt;
            if ((GetAsyncKeyState(VK_LEFT) & 0x8000) != 0)  renderer_.AdjustCameraOrbit(-arrowSpeed, 0.0f, 0.0f);
            if ((GetAsyncKeyState(VK_RIGHT) & 0x8000) != 0) renderer_.AdjustCameraOrbit(+arrowSpeed, 0.0f, 0.0f);
            if ((GetAsyncKeyState(VK_UP) & 0x8000) != 0)    renderer_.AdjustCameraOrbit(0.0f, +arrowSpeed * 0.75f, 0.0f);
            if ((GetAsyncKeyState(VK_DOWN) & 0x8000) != 0)  renderer_.AdjustCameraOrbit(0.0f, -arrowSpeed * 0.75f, 0.0f);
        }

        if (textFocus_ != ETextFocus::None)
        {
            return;
        }

        BattleshipGameLogic& game = node_.GetGame();
        uint8_t localSlot = node_.GetLocalSlot();

        for (WPARAM key : input_.keyPresses)
        {
            if (key == VK_HOME)
            {
                renderer_.ResetCameraForMode(game.GetRuleMode(), phase, game.GetSharedBoard().GetWidth());
            }
            else if (key == VK_OEM_PLUS || key == VK_ADD)
            {
                renderer_.AdjustCameraOrbit(0.0f, 0.0f, -1.8f);
            }
            else if (key == VK_OEM_MINUS || key == VK_SUBTRACT)
            {
                renderer_.AdjustCameraOrbit(0.0f, 0.0f, +1.8f);
            }
            else if (phase == EMatchPhase::Lobby)
            {
                if (key == VK_RETURN)
                {
                    bool curReady = game.GetPlayer(localSlot).ready;
                    node_.SetLocalReady(!curReady);
                    audio_.PlayCue(ESoundCue::SonarPing, 0.6f);
                }
            }
            else if (phase == EMatchPhase::Placement)
            {
                bool locked = game.GetPlayer(localSlot).placementDone;
                if (key == 'T')
                {
                    textFocus_ = ETextFocus::ChatInput;
                }
                else if (key == 'R' && !locked)
                {
                    placementOrient_ = (placementOrient_ == EOrientation::Horizontal)
                        ? EOrientation::Vertical
                        : EOrientation::Horizontal;
                }
                else if (key == 'A' && !locked)
                {
                    AutoPlaceLocalShips();
                }
                else if (key == 'C' && !locked)
                {
                    game.ClearPlayerShips(localSlot);
                    placementShipIdx_ = 0;
                }
                else if (key == VK_F5)
                {
                    SaveCurrentPreset();
                }
                else if (key == VK_F9 && !locked)
                {
                    LoadSavedPreset();
                }
                else if (key == VK_RETURN && !locked)
                {
                    TryLockInFleet();
                }
                else if (key >= '1' && key <= '5' && !locked)
                {
                    placementShipIdx_ = static_cast<int>(key - '1');
                }
            }
            else if (phase == EMatchPhase::Battle || phase == EMatchPhase::GameOver)
            {
                if (key == 'T')
                {
                    textFocus_ = ETextFocus::ChatInput;
                }
                else if (key == 'Q')
                {
                    CycleTargetOpponent(-1);
                }
                else if (key == 'E')
                {
                    CycleTargetOpponent(+1);
                }
                else if (key >= '1' && key <= '8')
                {
                    uint8_t reqSlot = static_cast<uint8_t>(key - '1');
                    if (reqSlot != localSlot && game.GetPlayer(reqSlot).occupied)
                    {
                        selectedTargetSlot_ = reqSlot;
                    }
                }
            }
        }

        if (phase == EMatchPhase::Placement && input_.rightReleasedQuick && !game.GetPlayer(localSlot).placementDone)
        {
            placementOrient_ = (placementOrient_ == EOrientation::Horizontal)
                ? EOrientation::Vertical
                : EOrientation::Horizontal;
        }
    }

    void AutoPlaceLocalShips()
    {
        BattleshipGameLogic& game = node_.GetGame();
        uint8_t localSlot = node_.GetLocalSlot();
        uint32_t seed = static_cast<uint32_t>(GetTickCount64() & 0xFFFFFFFFu) ^ (static_cast<uint32_t>(localSlot) * 7919u);
        game.ClearPlayerShips(localSlot);
        game.AutoPlaceForPlayer(localSlot, seed);
        placementShipIdx_ = FindFirstUnplacedShipIndex();
        audio_.PlayCue(ESoundCue::SonarPing, 0.7f);
    }

    void SaveCurrentPreset()
    {
        const BattleshipGameLogic& game = node_.GetGame();
        uint8_t localSlot = node_.GetLocalSlot();
        const BattleshipBoard& board = (game.GetRuleMode() == EGameRuleMode::SharedOceanArena)
            ? game.GetSharedBoard()
            : game.GetIndividualBoard(localSlot);

        std::vector<ShipInstance> ships = board.GetPlayerShips(localSlot);
        if (ships.empty())
        {
            statusBanner_ = "Place ships before saving preset.";
            return;
        }
        SectorBounds sec = game.GetPlacementBoundsForSlot(localSlot);
        for (ShipInstance& s : ships)
        {
            s.origin.x -= sec.minX;
            s.origin.y -= sec.minY;
        }
        if (ProfileAndConfig::SaveFleetPreset("commander_preset", ships))
        {
            statusBanner_ = "Saved fleet preset [commander_preset].";
            audio_.PlayCue(ESoundCue::SonarPing, 0.65f);
        }
    }

    void LoadSavedPreset()
    {
        BattleshipGameLogic& game = node_.GetGame();
        uint8_t localSlot = node_.GetLocalSlot();
        std::vector<ShipInstance> ships;
        if (!ProfileAndConfig::LoadFleetPreset("commander_preset", ships) || ships.empty())
        {
            statusBanner_ = "No saved preset found (press F5 to save one).";
            return;
        }

        SectorBounds sec = game.GetPlacementBoundsForSlot(localSlot);
        game.ClearPlayerShips(localSlot);
        for (const ShipInstance& s : ships)
        {
            GridCoord targetOrigin{s.origin.x + sec.minX, s.origin.y + sec.minY};
            game.PlacePlayerShip(localSlot, s.type, targetOrigin, s.orientation);
        }
        placementShipIdx_ = FindFirstUnplacedShipIndex();
        statusBanner_ = "Loaded fleet preset [commander_preset].";
        audio_.PlayCue(ESoundCue::SonarPing, 0.65f);
    }

    void TryLockInFleet()
    {
        BattleshipGameLogic& game = node_.GetGame();
        uint8_t localSlot = node_.GetLocalSlot();
        const BattleshipBoard& board = (game.GetRuleMode() == EGameRuleMode::SharedOceanArena)
            ? game.GetSharedBoard()
            : game.GetIndividualBoard(localSlot);

        if (!board.HasCompleteFleet(localSlot))
        {
            statusBanner_ = "Place all 5 ships before locking in!";
            return;
        }
        if (node_.SubmitLocalFleetPlacement())
        {
            statusBanner_ = "Fleet locked in! Waiting for peers...";
            audio_.PlayCue(ESoundCue::SonarPing, 0.85f);
        }
    }

    bool ClickButton(int id, float x, float y, float w, float h, const std::string& label, bool enabled = true, bool active = false)
    {
        bool hovered = enabled && PointInRect(input_.mouseX, input_.mouseY, x, y, w, h);
        if (!enabled)
        {
            renderer_.DrawRect2D(x, y, w, h, Color4(0.06f, 0.09f, 0.14f, 0.72f));
            renderer_.DrawBorderRect2D(x, y, w, h, 1.0f, Color4(0.20f, 0.25f, 0.32f, 0.65f));
            float tw = renderer_.MeasureTextWidth(1.5f, label);
            renderer_.DrawText2D(x + (w - tw) * 0.5f, y + (h - 12.0f) * 0.5f, 1.5f, Color4(0.45f, 0.50f, 0.58f, 0.80f), label);
            return false;
        }

        renderer_.DrawButton2D(id, x, y, w, h, label, hovered, active);
        if (hovered && input_.leftPressedEdge)
        {
            uiConsumedClick_ = true;
            return true;
        }
        return false;
    }

    void DrawInputField(float x, float y, float w, float h, const std::string& value, ETextFocus focusTag, const char* placeholder)
    {
        bool focused = (textFocus_ == focusTag);
        bool hovered = PointInRect(input_.mouseX, input_.mouseY, x, y, w, h);

        renderer_.DrawRect2D(x, y, w, h, focused ? Color4(0.05f, 0.14f, 0.24f, 0.96f) : Color4(0.04f, 0.09f, 0.16f, 0.92f));
        renderer_.DrawBorderRect2D(x, y, w, h, focused ? 2.0f : 1.5f, focused ? Color4(0.35f, 0.92f, 1.0f, 1.0f) : Color4(0.24f, 0.44f, 0.64f, 0.88f));

        std::string shown = value;
        Color4 col(0.95f, 0.98f, 1.0f, 1.0f);
        if (shown.empty() && !focused && placeholder)
        {
            shown = placeholder;
            col = Color4(0.48f, 0.58f, 0.70f, 0.85f);
        }
        if (focused && (static_cast<int>(uiClock_ * 2.5f) % 2 == 0))
        {
            shown.push_back('|');
        }
        renderer_.DrawText2D(x + 10.0f, y + (h - 14.0f) * 0.5f, 1.75f, col, shown);

        if (hovered && input_.leftPressedEdge)
        {
            if (textFocus_ == ETextFocus::Callsign && focusTag != ETextFocus::Callsign)
            {
                CommitCallsignEdit();
            }
            textFocus_ = focusTag;
            uiConsumedClick_ = true;
        }
    }

    void RenderLobbyUI()
    {
        BattleshipGameLogic& game = node_.GetGame();
        uint8_t localSlot = node_.GetLocalSlot();
        float W = static_cast<float>(renderer_.GetWidth());
        float H = static_cast<float>(renderer_.GetHeight());

        renderer_.DrawRect2D(0.0f, 0.0f, W, 68.0f, Color4(0.03f, 0.08f, 0.16f, 0.92f));
        renderer_.DrawBorderRect2D(0.0f, 0.0f, W, 68.0f, 2.0f, Color4(0.20f, 0.54f, 0.82f, 0.85f));
        renderer_.DrawText2D(24.0f, 14.0f, 2.5f, Color4(0.92f, 0.97f, 1.0f, 1.0f), "BATTLESHIP 3D : P2P NAVAL COMMAND");

        char netInfo[160]{};
        std::snprintf(
            netInfo,
            sizeof(netInfo),
            "Bound UDP Port: %u   |   Local Peer ID: 0x%08X   |   Slot: #%u   |   %s",
            static_cast<unsigned>(node_.GetListenPort()),
            node_.GetLocalPeerId(),
            static_cast<unsigned>(localSlot + 1),
            node_.IsLobbyLeader() ? "LOBBY LEADER" : "PEER CLIENT");
        renderer_.DrawText2D(24.0f, 44.0f, 1.5f, Color4(0.46f, 0.84f, 0.98f, 1.0f), netInfo);

        float leftX = 28.0f;
        float topY = 88.0f;
        float leftW = std::max(430.0f, W * 0.44f);
        float panelH = H - 116.0f;

        renderer_.DrawRect2D(leftX, topY, leftW, panelH, Color4(0.04f, 0.09f, 0.17f, 0.88f));
        renderer_.DrawBorderRect2D(leftX, topY, leftW, panelH, 1.5f, Color4(0.22f, 0.48f, 0.72f, 0.85f));
        if (PointInRect(input_.mouseX, input_.mouseY, leftX, topY, leftW, panelH) && input_.leftPressedEdge)
        {
            if (!PointInRect(input_.mouseX, input_.mouseY, leftX + 18.0f, topY + 42.0f, leftW - 36.0f, 34.0f) &&
                !PointInRect(input_.mouseX, input_.mouseY, leftX + 18.0f, topY + 246.0f, leftW - 156.0f, 34.0f) &&
                textFocus_ != ETextFocus::None)
            {
                if (textFocus_ == ETextFocus::Callsign) CommitCallsignEdit();
                textFocus_ = ETextFocus::None;
            }
        }

        float cx = leftX + 18.0f;
        float cy = topY + 18.0f;
        renderer_.DrawText2D(cx, cy, 1.6f, Color4(0.75f, 0.88f, 1.0f, 1.0f), "CALLSIGN (Click box to edit):");
        cy += 22.0f;
        DrawInputField(cx, cy, leftW - 36.0f, 34.0f, callsignText_, ETextFocus::Callsign, "Commander");
        cy += 46.0f;

        renderer_.DrawText2D(cx, cy, 1.6f, Color4(0.75f, 0.88f, 1.0f, 1.0f), "GAME RULE MODE:");
        cy += 22.0f;
        std::string modeLabel = std::string("Mode: ") + GetRuleModeName(game.GetRuleMode()) + " [Click to Cycle]";
        if (ClickButton(101, cx, cy, leftW - 36.0f, 36.0f, modeLabel, node_.IsLobbyLeader(), false))
        {
            int next = (static_cast<int>(game.GetRuleMode()) + 1) % 3;
            selectedRuleMode_ = static_cast<EGameRuleMode>(next);
            node_.SetRuleModeAndSync(selectedRuleMode_);
            audio_.PlayCue(ESoundCue::SonarPing, 0.55f);
        }
        cy += 48.0f;

        float halfBtnW = (leftW - 48.0f) * 0.5f;
        if (ClickButton(102, cx, cy, halfBtnW, 38.0f, "Host New Lobby", true, false))
        {
            CommitCallsignEdit();
            uint16_t curPort = node_.GetListenPort();
            node_.StopNode();
            node_.StartNode(curPort, callsignText_);
            node_.HostNewLobby(selectedRuleMode_, callsignText_ + "'s Fleet");
            audio_.PlayCue(ESoundCue::SonarPing, 0.7f);
        }
        if (ClickButton(103, cx + halfBtnW + 12.0f, cy, halfBtnW, 38.0f, "Scan LAN / Localhost", true, false))
        {
            node_.BroadcastDiscoveryQuery();
            statusBanner_ = "Scanning LAN & localhost ports 27770..27785...";
            audio_.PlayCue(ESoundCue::SonarPing, 0.7f);
        }
        cy += 52.0f;

        renderer_.DrawText2D(cx, cy, 1.6f, Color4(0.75f, 0.88f, 1.0f, 1.0f), "DIRECT JOIN PEER (IP:Port):");
        cy += 22.0f;
        DrawInputField(cx, cy, leftW - 156.0f, 34.0f, joinEndpointText_, ETextFocus::JoinEndpoint, "127.0.0.1:27777");
        if (ClickButton(104, cx + leftW - 144.0f, cy, 108.0f, 34.0f, "Join IP", true, false))
        {
            CommitCallsignEdit();
            std::string ip;
            uint16_t port = DEFAULT_P2P_PORT;
            if (ParseEndpointString(joinEndpointText_, ip, port))
            {
                node_.JoinPeer(ip, port);
                statusBanner_ = "Joining " + ip + ":" + std::to_string(port) + "...";
            }
        }
        cy += 48.0f;

        renderer_.DrawText2D(cx, cy, 1.6f, Color4(0.98f, 0.86f, 0.42f, 1.0f), "DISCOVERED SESSIONS (Click any row to Join):");
        cy += 24.0f;

        const auto& sessions = node_.GetDiscoveredSessions();
        float listH = std::max(80.0f, topY + panelH - cy - 16.0f);
        renderer_.DrawRect2D(cx, cy, leftW - 36.0f, listH, Color4(0.02f, 0.05f, 0.11f, 0.88f));
        renderer_.DrawBorderRect2D(cx, cy, leftW - 36.0f, listH, 1.0f, Color4(0.18f, 0.36f, 0.56f, 0.85f));

        if (sessions.empty())
        {
            renderer_.DrawText2D(cx + 12.0f, cy + 14.0f, 1.5f, Color4(0.52f, 0.64f, 0.78f, 0.9f), "No LAN sessions found yet. Click 'Scan LAN / Localhost'.");
        }
        else
        {
            float sy = cy + 6.0f;
            for (size_t i = 0; i < sessions.size() && sy + 32.0f <= cy + listH; ++i)
            {
                const DiscoveredSession& ds = sessions[i];
                char rowBuf[192]{};
                std::snprintf(
                    rowBuf,
                    sizeof(rowBuf),
                    "%s | %s:%u | %s (%u/%u)",
                    ds.sessionTitle.c_str(),
                    ds.hostIp.c_str(),
                    static_cast<unsigned>(ds.hostPort),
                    GetRuleModeName(ds.ruleMode),
                    static_cast<unsigned>(ds.currentPlayers),
                    static_cast<unsigned>(ds.maxPlayers));
                if (ClickButton(200 + static_cast<int>(i), cx + 6.0f, sy, leftW - 48.0f, 30.0f, rowBuf, true, false))
                {
                    CommitCallsignEdit();
                    node_.JoinPeer(ds.hostIp, ds.hostPort);
                }
                sy += 34.0f;
            }
        }

        float rightX = leftX + leftW + 22.0f;
        float rightW = W - rightX - 28.0f;
        renderer_.DrawRect2D(rightX, topY, rightW, panelH, Color4(0.04f, 0.09f, 0.17f, 0.88f));
        renderer_.DrawBorderRect2D(rightX, topY, rightW, panelH, 1.5f, Color4(0.22f, 0.48f, 0.72f, 0.85f));

        float rx = rightX + 18.0f;
        float ry = topY + 18.0f;
        renderer_.DrawText2D(rx, ry, 1.85f, Color4(0.92f, 0.97f, 1.0f, 1.0f), "8-SLOT FLEET ROSTER (2-8 PLAYERS)");

        bool canAddBot = node_.IsLobbyLeader() && game.GetOccupiedPlayerCount() < MAX_PLAYERS;
        if (ClickButton(105, rightX + rightW - 178.0f, ry - 4.0f, 160.0f, 32.0f, "+ Add AI Bot", canAddBot, false))
        {
            node_.AddBotOpponent();
            audio_.PlayCue(ESoundCue::SonarPing, 0.6f);
        }
        ry += 38.0f;

        float slotRowH = std::min(46.0f, (panelH - 140.0f) / 8.0f);
        for (uint8_t s = 0; s < MAX_PLAYERS; ++s)
        {
            const PlayerSlotInfo& p = game.GetPlayer(s);
            float rowY = ry + static_cast<float>(s) * (slotRowH + 4.0f);
            Color4 rowBg = p.occupied
                ? (s == localSlot ? Color4(0.09f, 0.22f, 0.36f, 0.92f) : Color4(0.06f, 0.14f, 0.24f, 0.88f))
                : Color4(0.03f, 0.06f, 0.11f, 0.70f);
            renderer_.DrawRect2D(rx, rowY, rightW - 36.0f, slotRowH, rowBg);
            renderer_.DrawBorderRect2D(rx, rowY, rightW - 36.0f, slotRowH, 1.0f, D3D11Renderer::GetPlayerSlotAccentColor(s, p.occupied ? 0.9f : 0.3f));

            renderer_.DrawRect2D(rx + 6.0f, rowY + 6.0f, 8.0f, slotRowH - 12.0f, D3D11Renderer::GetPlayerSlotAccentColor(s, 1.0f));

            char slotLine[160]{};
            if (p.occupied)
            {
                const char* role = (s == localSlot) ? "YOU" : (p.isBot ? "AI BOT" : "P2P PEER");
                std::snprintf(slotLine, sizeof(slotLine), "[%u]  %-20s   (%s)", static_cast<unsigned>(s + 1), p.playerName, role);
                renderer_.DrawText2D(rx + 24.0f, rowY + (slotRowH - 14.0f) * 0.5f, 1.65f, Color4(0.95f, 0.98f, 1.0f, 1.0f), slotLine);

                std::string rdyText = p.ready ? "READY" : "NOT READY";
                Color4 rdyCol = p.ready ? Color4(0.28f, 0.98f, 0.54f, 1.0f) : Color4(1.0f, 0.72f, 0.26f, 1.0f);
                float rdyW = renderer_.MeasureTextWidth(1.65f, rdyText);
                renderer_.DrawText2D(rx + rightW - 52.0f - rdyW, rowY + (slotRowH - 14.0f) * 0.5f, 1.65f, rdyCol, rdyText);
            }
            else
            {
                std::snprintf(slotLine, sizeof(slotLine), "[%u]  -- Open Naval Slot --", static_cast<unsigned>(s + 1));
                renderer_.DrawText2D(rx + 24.0f, rowY + (slotRowH - 14.0f) * 0.5f, 1.55f, Color4(0.44f, 0.54f, 0.66f, 0.85f), slotLine);
            }
        }

        float bottomBtnY = topY + panelH - 56.0f;
        float actionW = (rightW - 48.0f) * 0.5f;
        bool isReady = game.GetPlayer(localSlot).ready;
        if (ClickButton(106, rx, bottomBtnY, actionW, 42.0f, isReady ? "Ready! [Enter to Unready]" : "Toggle Ready [Enter]", true, isReady))
        {
            node_.SetLocalReady(!isReady);
            audio_.PlayCue(ESoundCue::SonarPing, 0.65f);
        }

        bool canStart = node_.IsLobbyLeader() && game.CanStartMatch();
        if (ClickButton(107, rx + actionW + 12.0f, bottomBtnY, actionW, 42.0f, "Start Match", canStart, canStart))
        {
            node_.RequestStartMatch();
            audio_.PlayCue(ESoundCue::SonarPing, 0.95f);
        }

        if (!statusBanner_.empty())
        {
            renderer_.DrawText2D(28.0f, H - 22.0f, 1.45f, Color4(0.65f, 0.86f, 1.0f, 0.95f), statusBanner_);
        }
    }

    void RenderPlacementUI()
    {
        BattleshipGameLogic& game = node_.GetGame();
        uint8_t localSlot = node_.GetLocalSlot();
        const BattleshipBoard& board = (game.GetRuleMode() == EGameRuleMode::SharedOceanArena)
            ? game.GetSharedBoard()
            : game.GetIndividualBoard(localSlot);

        float W = static_cast<float>(renderer_.GetWidth());

        renderer_.DrawRect2D(0.0f, 0.0f, W, 56.0f, Color4(0.03f, 0.08f, 0.16f, 0.92f));
        renderer_.DrawBorderRect2D(0.0f, 0.0f, W, 56.0f, 2.0f, Color4(0.22f, 0.62f, 0.88f, 0.88f));

        int readyFleets = 0;
        int totalPlayers = 0;
        for (uint8_t s = 0; s < MAX_PLAYERS; ++s)
        {
            const PlayerSlotInfo& p = game.GetPlayer(s);
            if (p.occupied)
            {
                ++totalPlayers;
                if (p.placementDone) ++readyFleets;
            }
        }

        char headerBuf[180]{};
        std::snprintf(
            headerBuf,
            sizeof(headerBuf),
            "DEPLOY YOUR FLEET  |  %s  |  %d / %d Fleets Ready",
            GetRuleModeName(game.GetRuleMode()),
            readyFleets,
            totalPlayers);
        renderer_.DrawText2D(22.0f, 18.0f, 2.0f, Color4(0.95f, 0.98f, 1.0f, 1.0f), headerBuf);

        float px = 20.0f;
        float py = 72.0f;
        float pw = 330.0f;
        float ph = 428.0f;
        renderer_.DrawRect2D(px, py, pw, ph, Color4(0.04f, 0.09f, 0.17f, 0.90f));
        renderer_.DrawBorderRect2D(px, py, pw, ph, 1.5f, Color4(0.24f, 0.52f, 0.78f, 0.88f));
        if (PointInRect(input_.mouseX, input_.mouseY, px, py, pw, ph) && input_.leftPressedEdge)
        {
            uiConsumedClick_ = true;
        }

        bool locked = game.GetPlayer(localSlot).placementDone;
        float iy = py + 14.0f;
        renderer_.DrawText2D(px + 14.0f, iy, 1.65f, Color4(0.75f, 0.90f, 1.0f, 1.0f), "VESSELS TO DEPLOY:");
        iy += 24.0f;

        for (int i = 0; i < FLEET_SHIP_COUNT; ++i)
        {
            EShipType st = static_cast<EShipType>(i);
            bool placed = IsShipTypePlaced(board, localSlot, st);
            char shipRow[96]{};
            std::snprintf(
                shipRow,
                sizeof(shipRow),
                "%d. %s [%d] %s",
                i + 1,
                GetShipName(st),
                GetShipLength(st),
                placed ? "(PLACED)" : "");
            if (ClickButton(300 + i, px + 14.0f, iy, pw - 28.0f, 30.0f, shipRow, !locked, placementShipIdx_ == i && !placed))
            {
                placementShipIdx_ = i;
            }
            iy += 34.0f;
        }

        iy += 6.0f;
        std::string rotLabel = std::string("Rotate [R / Right-Click]: ") +
            (placementOrient_ == EOrientation::Horizontal ? "Horizontal" : "Vertical");
        if (ClickButton(310, px + 14.0f, iy, pw - 28.0f, 32.0f, rotLabel, !locked, false))
        {
            placementOrient_ = (placementOrient_ == EOrientation::Horizontal) ? EOrientation::Vertical : EOrientation::Horizontal;
        }
        iy += 38.0f;

        float halfW = (pw - 36.0f) * 0.5f;
        if (ClickButton(311, px + 14.0f, iy, halfW, 32.0f, "Auto-Place [A]", !locked, false))
        {
            AutoPlaceLocalShips();
        }
        if (ClickButton(312, px + 22.0f + halfW, iy, halfW, 32.0f, "Clear [C]", !locked, false))
        {
            game.ClearPlayerShips(localSlot);
            placementShipIdx_ = 0;
        }
        iy += 38.0f;

        if (ClickButton(313, px + 14.0f, iy, halfW, 32.0f, "Save Preset [F5]", true, false))
        {
            SaveCurrentPreset();
        }
        if (ClickButton(314, px + 22.0f + halfW, iy, halfW, 32.0f, "Load Preset [F9]", !locked, false))
        {
            LoadSavedPreset();
        }
        iy += 42.0f;

        bool canLock = !locked && board.HasCompleteFleet(localSlot);
        std::string lockLabel = locked ? "Waiting for Peers..." : "Lock In Fleet [Enter]";
        if (ClickButton(315, px + 14.0f, iy, pw - 28.0f, 40.0f, lockLabel, canLock, locked))
        {
            TryLockInFleet();
        }

        RenderBattleLogAndChatPanel();
    }

    void RenderBattleAndGameOverUI(EMatchPhase phase)
    {
        BattleshipGameLogic& game = node_.GetGame();
        uint8_t localSlot = node_.GetLocalSlot();
        float W = static_cast<float>(renderer_.GetWidth());
        float H = static_cast<float>(renderer_.GetHeight());

        bool myTurn = (phase == EMatchPhase::Battle) &&
                      (game.GetActiveTurnSlot() == localSlot) &&
                      !game.GetPlayer(localSlot).eliminated;

        Color4 topBarBg = myTurn
            ? Color4(0.05f, 0.24f, 0.16f, 0.92f)
            : Color4(0.03f, 0.08f, 0.16f, 0.92f);
        Color4 topBorder = myTurn
            ? Color4(0.32f, 0.98f, 0.56f, 0.95f)
            : Color4(0.22f, 0.54f, 0.84f, 0.90f);

        renderer_.DrawRect2D(0.0f, 0.0f, W, 56.0f, topBarBg);
        renderer_.DrawBorderRect2D(0.0f, 0.0f, W, 56.0f, 2.0f, topBorder);

        std::string turnBanner;
        Color4 bannerCol;
        if (phase == EMatchPhase::GameOver)
        {
            turnBanner = "MATCH COMPLETE";
            bannerCol = Color4(1.0f, 0.88f, 0.36f, 1.0f);
        }
        else if (myTurn)
        {
            turnBanner = "YOUR TURN - Shots Remaining: " + std::to_string(game.GetShotsRemainingInTurn());
            bannerCol = Color4(0.45f, 1.0f, 0.62f, 1.0f);
        }
        else
        {
            const PlayerSlotInfo& activeP = game.GetPlayer(game.GetActiveTurnSlot());
            turnBanner = std::string("Waiting for ") + (activeP.playerName[0] ? activeP.playerName : "Opponent") + "...";
            bannerCol = Color4(0.76f, 0.88f, 1.0f, 1.0f);
        }

        renderer_.DrawText2D(20.0f, 18.0f, 2.1f, bannerCol, turnBanner);

        std::string modeRight = GetRuleModeName(game.GetRuleMode());
        float mrw = renderer_.MeasureTextWidth(1.65f, modeRight);
        renderer_.DrawText2D(W - mrw - 22.0f, 20.0f, 1.65f, Color4(0.68f, 0.86f, 1.0f, 1.0f), modeRight);

        if (game.GetRuleMode() != EGameRuleMode::SharedOceanArena)
        {
            float stripY = 62.0f;
            float tabX = 18.0f;
            for (uint8_t s = 0; s < MAX_PLAYERS; ++s)
            {
                if (s == localSlot)
                {
                    continue;
                }
                const PlayerSlotInfo& p = game.GetPlayer(s);
                if (!p.occupied)
                {
                    continue;
                }

                char tabLabel[96]{};
                if (p.eliminated)
                {
                    std::snprintf(tabLabel, sizeof(tabLabel), "[%u] %s (ELIMINATED)", static_cast<unsigned>(s + 1), p.playerName);
                }
                else
                {
                    std::snprintf(tabLabel, sizeof(tabLabel), "[%u] %s (%u ships)", static_cast<unsigned>(s + 1), p.playerName, static_cast<unsigned>(p.shipsRemaining));
                }

                float tabW = std::max(158.0f, renderer_.MeasureTextWidth(1.45f, tabLabel) + 22.0f);
                if (ClickButton(400 + s, tabX, stripY, tabW, 30.0f, tabLabel, true, selectedTargetSlot_ == s))
                {
                    selectedTargetSlot_ = s;
                }
                tabX += tabW + 8.0f;
            }

            float sx = 0.0f, sy = 0.0f;
            Vec3 leftTitlePos = D3D11Renderer::GetLeftBoardCenter();
            leftTitlePos.z += 5.7f;
            if (renderer_.ProjectWorldToScreen(leftTitlePos, sx, sy) && sy > 96.0f && sy < H - 40.0f)
            {
                std::string lbl = "YOUR FLEET (" + std::to_string(game.GetPlayer(localSlot).shipsRemaining) + " ships)";
                float lw = renderer_.MeasureTextWidth(1.65f, lbl);
                renderer_.DrawText2D(sx - lw * 0.5f, sy, 1.65f, Color4(0.55f, 0.88f, 1.0f, 0.95f), lbl);
            }

            Vec3 rightTitlePos = D3D11Renderer::GetRightBoardCenter();
            rightTitlePos.z += 5.7f;
            if (renderer_.ProjectWorldToScreen(rightTitlePos, sx, sy) && sy > 96.0f && sy < H - 40.0f)
            {
                const PlayerSlotInfo& tp = game.GetPlayer(selectedTargetSlot_);
                std::string lbl = std::string("TARGET: ") + tp.playerName;
                float lw = renderer_.MeasureTextWidth(1.65f, lbl);
                renderer_.DrawText2D(sx - lw * 0.5f, sy, 1.65f, Color4(1.0f, 0.76f, 0.42f, 0.95f), lbl);
            }
        }

        std::string camHint = "Orbit: Right-Drag / Arrows  |  Zoom: Wheel / +/-  |  Reset: Home  |  Switch Target: 1-8 / Q,E";
        float chw = renderer_.MeasureTextWidth(1.35f, camHint);
        renderer_.DrawText2D(W - chw - 18.0f, H - 22.0f, 1.35f, Color4(0.58f, 0.74f, 0.90f, 0.88f), camHint);

        RenderBattleLogAndChatPanel();

        if (phase == EMatchPhase::GameOver)
        {
            RenderGameOverModal();
        }
    }

    void RenderBattleLogAndChatPanel()
    {
        const BattleshipGameLogic& game = node_.GetGame();
        float H = static_cast<float>(renderer_.GetHeight());

        float bx = 18.0f;
        float bw = 450.0f;
        float bh = 212.0f;
        float by = H - bh - 18.0f;

        renderer_.DrawRect2D(bx, by, bw, bh, Color4(0.03f, 0.07f, 0.14f, 0.84f));
        renderer_.DrawBorderRect2D(bx, by, bw, bh, 1.5f, Color4(0.20f, 0.45f, 0.68f, 0.82f));
        if (PointInRect(input_.mouseX, input_.mouseY, bx, by, bw, bh) && input_.leftPressedEdge)
        {
            uiConsumedClick_ = true;
        }

        renderer_.DrawText2D(bx + 10.0f, by + 8.0f, 1.45f, Color4(0.65f, 0.86f, 1.0f, 1.0f), "BATTLE LOG & P2P COMMS");

        std::vector<std::string> combined;
        size_t logStart = battleLog_.size() > 5 ? battleLog_.size() - 5 : 0;
        for (size_t i = logStart; i < battleLog_.size(); ++i)
        {
            combined.push_back(battleLog_[i]);
        }
        const auto& chats = game.GetChatLog();
        size_t chatStart = chats.size() > 4 ? chats.size() - 4 : 0;
        for (size_t i = chatStart; i < chats.size(); ++i)
        {
            combined.push_back("[" + chats[i].senderName + "]: " + chats[i].text);
        }
        while (combined.size() > 7)
        {
            combined.erase(combined.begin());
        }

        float ly = by + 28.0f;
        for (const std::string& line : combined)
        {
            std::string clipped = line.size() > 54 ? line.substr(0, 54) : line;
            bool isChat = !clipped.empty() && clipped[0] == '[';
            Color4 c = isChat ? Color4(0.96f, 0.92f, 0.62f, 0.96f) : Color4(0.82f, 0.90f, 0.98f, 0.92f);
            renderer_.DrawText2D(bx + 10.0f, ly, 1.35f, c, clipped);
            ly += 19.0f;
        }

        DrawInputField(bx + 8.0f, by + bh - 36.0f, bw - 16.0f, 28.0f, chatDraft_, ETextFocus::ChatInput, "Press T to chat, Enter to send...");
    }

    void RenderGameOverModal()
    {
        BattleshipGameLogic& game = node_.GetGame();
        uint8_t localSlot = node_.GetLocalSlot();
        int winnerSlot = game.GetWinnerSlot();
        bool localWon = (winnerSlot == static_cast<int>(localSlot));

        float W = static_cast<float>(renderer_.GetWidth());
        float H = static_cast<float>(renderer_.GetHeight());
        float mw = std::min(780.0f, W - 80.0f);
        float mh = 420.0f;
        float mx = (W - mw) * 0.5f;
        float my = (H - mh) * 0.5f;

        renderer_.DrawRect2D(mx, my, mw, mh, Color4(0.03f, 0.08f, 0.16f, 0.95f));
        renderer_.DrawBorderRect2D(mx, my, mw, mh, 2.5f, localWon ? Color4(0.35f, 0.98f, 0.58f, 1.0f) : Color4(0.98f, 0.36f, 0.32f, 1.0f));
        if (PointInRect(input_.mouseX, input_.mouseY, mx, my, mw, mh) && input_.leftPressedEdge)
        {
            uiConsumedClick_ = true;
        }

        std::string title;
        if (localWon)
        {
            title = "VICTORY! NAVAL SUPREMACY ACHIEVED";
        }
        else if (winnerSlot >= 0 && winnerSlot < MAX_PLAYERS)
        {
            title = std::string("DEFEAT - WINNER: ") + game.GetPlayer(static_cast<uint8_t>(winnerSlot)).playerName;
        }
        else
        {
            title = "BATTLE CONCLUDED";
        }

        float tw = renderer_.MeasureTextWidth(2.4f, title);
        renderer_.DrawText2D(
            mx + (mw - tw) * 0.5f,
            my + 22.0f,
            2.4f,
            localWon ? Color4(0.42f, 1.0f, 0.62f, 1.0f) : Color4(1.0f, 0.52f, 0.38f, 1.0f),
            title);

        std::vector<PlayerSlotInfo> ranked;
        for (uint8_t s = 0; s < MAX_PLAYERS; ++s)
        {
            const PlayerSlotInfo& p = game.GetPlayer(s);
            if (p.occupied)
            {
                ranked.push_back(p);
            }
        }
        std::sort(ranked.begin(), ranked.end(), [winnerSlot](const PlayerSlotInfo& a, const PlayerSlotInfo& b) {
            if (static_cast<int>(a.slotIndex) == winnerSlot) return true;
            if (static_cast<int>(b.slotIndex) == winnerSlot) return false;
            if (a.shipsRemaining != b.shipsRemaining) return a.shipsRemaining > b.shipsRemaining;
            return a.hitsScored > b.hitsScored;
        });

        float ty = my + 74.0f;
        renderer_.DrawText2D(
            mx + 28.0f,
            ty,
            1.55f,
            Color4(0.66f, 0.86f, 1.0f, 1.0f),
            "RANK  CALLSIGN              SHIPS LEFT   HITS    SHOTS   ACCURACY");
        ty += 26.0f;

        for (size_t i = 0; i < ranked.size(); ++i)
        {
            const PlayerSlotInfo& p = ranked[i];
            float acc = (p.shotsFired > 0)
                ? (100.0f * static_cast<float>(p.hitsScored) / static_cast<float>(p.shotsFired))
                : 0.0f;

            char rowBuf[160]{};
            std::snprintf(
                rowBuf,
                sizeof(rowBuf),
                "#%-3u  %-20s  %-10u   %-5u   %-5u   %5.1f%%",
                static_cast<unsigned>(i + 1),
                p.playerName,
                static_cast<unsigned>(p.shipsRemaining),
                static_cast<unsigned>(p.hitsScored),
                static_cast<unsigned>(p.shotsFired),
                acc);

            Color4 rc = (p.slotIndex == localSlot)
                ? Color4(0.48f, 0.98f, 0.68f, 1.0f)
                : Color4(0.92f, 0.96f, 1.0f, 1.0f);
            renderer_.DrawText2D(mx + 28.0f, ty, 1.55f, rc, rowBuf);
            ty += 28.0f;
        }

        if (ClickButton(501, mx + (mw - 290.0f) * 0.5f, my + mh - 62.0f, 290.0f, 42.0f, "Play Again / Back to Lobby", true, true))
        {
            renderer_.ResetMatchVisuals();
            if (node_.IsLobbyLeader())
            {
                EGameRuleMode curMode = game.GetRuleMode();
                int botsBefore = 0;
                for (uint8_t s = 0; s < MAX_PLAYERS; ++s)
                {
                    if (game.GetPlayer(s).occupied && game.GetPlayer(s).isBot)
                    {
                        ++botsBefore;
                    }
                }
                node_.HostNewLobby(curMode, callsignText_ + "'s Fleet");
                for (int b = 0; b < botsBefore; ++b)
                {
                    node_.AddBotOpponent();
                }
            }
            else
            {
                game.SetPhase(EMatchPhase::Lobby);
            }
            audio_.PlayCue(ESoundCue::SonarPing, 0.8f);
        }
    }

    void TickFrame(float dt, bool vsync)
    {
        uiClock_ += dt;
        uiConsumedClick_ = false;

        node_.PollNetwork(dt);
        renderer_.UpdateAnimations(dt);

        BattleshipGameLogic& game = node_.GetGame();
        EMatchPhase phase = game.GetPhase();
        EGameRuleMode mode = game.GetRuleMode();
        uint8_t localSlot = node_.GetLocalSlot();

        if (phase != lastPhase_ || mode != lastMode_)
        {
            renderer_.ResetCameraForMode(mode, phase, game.GetSharedBoard().GetWidth());
            if (phase == EMatchPhase::Placement)
            {
                renderer_.ResetMatchVisuals();
                placementShipIdx_ = FindFirstUnplacedShipIndex();
                if (placementShipIdx_ < 0) placementShipIdx_ = 0;
            }
            else if (phase == EMatchPhase::Battle)
            {
                EnsureValidTargetSelection();
            }
            else if (phase == EMatchPhase::GameOver)
            {
                bool won = (game.GetWinnerSlot() == static_cast<int>(localSlot));
                audio_.PlayCue(won ? ESoundCue::VictoryFanfare : ESoundCue::DefeatHorn, 0.95f);
            }
            lastPhase_ = phase;
            lastMode_ = mode;
        }

        if (phase == EMatchPhase::Battle)
        {
            EnsureValidTargetSelection();
        }

        ProcessTextFocusInput();
        ProcessHotkeysAndCamera(dt, phase);

        SceneRenderParams sceneParams{};
        sceneParams.game = &game;
        sceneParams.localSlot = localSlot;
        sceneParams.selectedTargetSlot = selectedTargetSlot_;

        if (phase == EMatchPhase::Placement)
        {
            if (placementShipIdx_ < 0 || IsShipTypePlaced(
                    mode == EGameRuleMode::SharedOceanArena ? game.GetSharedBoard() : game.GetIndividualBoard(localSlot),
                    localSlot,
                    static_cast<EShipType>(placementShipIdx_)))
            {
                int nextUnplaced = FindFirstUnplacedShipIndex();
                if (nextUnplaced >= 0)
                {
                    placementShipIdx_ = nextUnplaced;
                }
            }

            const BattleshipBoard& pBoard = (mode == EGameRuleMode::SharedOceanArena)
                ? game.GetSharedBoard()
                : game.GetIndividualBoard(localSlot);
            GridCoord hovered{};
            if (renderer_.ScreenToGridCell(input_.mouseX, input_.mouseY, D3D11Renderer::GetSingleBoardCenter(), pBoard.GetWidth(), pBoard.GetHeight(), hovered))
            {
                sceneParams.hasHoverCell = true;
                sceneParams.hoverCell = hovered;
            }

            bool locked = game.GetPlayer(localSlot).placementDone;
            int unplaced = FindFirstUnplacedShipIndex();
            if (!locked && unplaced >= 0 && placementShipIdx_ >= 0 && placementShipIdx_ < FLEET_SHIP_COUNT)
            {
                EShipType shipType = static_cast<EShipType>(placementShipIdx_);
                if (!IsShipTypePlaced(pBoard, localSlot, shipType))
                {
                    SectorBounds sec = game.GetPlacementBoundsForSlot(localSlot);
                    const SectorBounds* secPtr = (mode == EGameRuleMode::SharedOceanArena) ? &sec : nullptr;
                    sceneParams.showPlacementGhost = sceneParams.hasHoverCell;
                    sceneParams.placementShipType = shipType;
                    sceneParams.placementOrientation = placementOrient_;
                    sceneParams.placementGhostValid = sceneParams.hasHoverCell &&
                        pBoard.CanPlaceShip(localSlot, shipType, sceneParams.hoverCell, placementOrient_, secPtr);
                }
            }
        }
        else if (phase == EMatchPhase::Battle)
        {
            Vec3 targetCenter = (mode == EGameRuleMode::SharedOceanArena)
                ? D3D11Renderer::GetSingleBoardCenter()
                : D3D11Renderer::GetRightBoardCenter();
            const BattleshipBoard& tBoard = (mode == EGameRuleMode::SharedOceanArena)
                ? game.GetSharedBoard()
                : game.GetIndividualBoard(selectedTargetSlot_);

            GridCoord hovered{};
            if (renderer_.ScreenToGridCell(input_.mouseX, input_.mouseY, targetCenter, tBoard.GetWidth(), tBoard.GetHeight(), hovered))
            {
                sceneParams.hasHoverCell = true;
                sceneParams.hoverCell = hovered;
            }
        }

        renderer_.BeginFrame();
        renderer_.Render3DScene(sceneParams);

        if (phase == EMatchPhase::Lobby)
        {
            RenderLobbyUI();
        }
        else if (phase == EMatchPhase::Placement)
        {
            RenderPlacementUI();
        }
        else
        {
            RenderBattleAndGameOverUI(phase);
        }

        if (input_.leftPressedEdge && !uiConsumedClick_)
        {
            if (textFocus_ != ETextFocus::None)
            {
                if (textFocus_ == ETextFocus::Callsign)
                {
                    CommitCallsignEdit();
                }
                textFocus_ = ETextFocus::None;
            }

            if (phase == EMatchPhase::Placement && sceneParams.showPlacementGhost && sceneParams.placementGhostValid)
            {
                if (game.PlacePlayerShip(localSlot, sceneParams.placementShipType, sceneParams.hoverCell, placementOrient_))
                {
                    audio_.PlayCue(ESoundCue::WaterSplash, 0.70f);
                    int nextIdx = FindFirstUnplacedShipIndex();
                    if (nextIdx >= 0)
                    {
                        placementShipIdx_ = nextIdx;
                    }
                }
            }
            else if (phase == EMatchPhase::Battle && sceneParams.hasHoverCell)
            {
                if (game.CanPlayerFire(localSlot, selectedTargetSlot_, sceneParams.hoverCell))
                {
                    node_.SendFireShot(selectedTargetSlot_, sceneParams.hoverCell);
                }
            }
        }

        lastPresentSucceeded_ = renderer_.EndFrame(vsync);
    }

    HWND hwnd_ = nullptr;
    WindowInputState& input_;
    CliOptions opts_;

    D3D11Renderer renderer_;
    AudioSystem audio_;
    P2PPeerNode node_;

    std::string callsignText_;
    std::string joinEndpointText_;
    std::string chatDraft_;
    std::string statusBanner_;
    std::vector<std::string> battleLog_;

    ETextFocus textFocus_ = ETextFocus::None;
    EGameRuleMode selectedRuleMode_ = EGameRuleMode::IndividualClassic;
    EMatchPhase lastPhase_ = EMatchPhase::Lobby;
    EGameRuleMode lastMode_ = EGameRuleMode::IndividualClassic;

    int placementShipIdx_ = 0;
    EOrientation placementOrient_ = EOrientation::Horizontal;
    uint8_t selectedTargetSlot_ = 1;
    float uiClock_ = 0.0f;
    bool uiConsumedClick_ = false;
    bool lastPresentSucceeded_ = true;
};

} // namespace

int main(int argc, char** argv)
{
    CliOptions opts = ParseCommandLineArgs(argc, argv);

    HINSTANCE hInstance = GetModuleHandleA(nullptr);
    const char* className = "BattleshipStandalone3DWndClass";

    WNDCLASSEXA wc{};
    wc.cbSize = sizeof(WNDCLASSEXA);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = BattleshipWndProc;
    wc.hInstance = hInstance;
    wc.hCursor = LoadCursorA(nullptr, IDC_ARROW);
    wc.lpszClassName = className;
    RegisterClassExA(&wc);

    WindowInputState inputState{};
    if (opts.smokeTest)
    {
        inputState.width = 1280;
        inputState.height = 720;
    }

    RECT wr{0, 0, inputState.width, inputState.height};
    AdjustWindowRect(&wr, WS_OVERLAPPEDWINDOW, FALSE);

    HWND hwnd = CreateWindowExA(
        0,
        className,
        "Battleship 3D - Multiplayer P2P Naval Combat",
        WS_OVERLAPPEDWINDOW,
        CW_USEDEFAULT,
        CW_USEDEFAULT,
        wr.right - wr.left,
        wr.bottom - wr.top,
        nullptr,
        nullptr,
        hInstance,
        &inputState);

    if (!hwnd)
    {
        std::fprintf(stderr, "[BattleshipStandalone] Failed to create Win32 window.\n");
        return 1;
    }

    ShowWindow(hwnd, opts.smokeTest ? SW_SHOWNOACTIVATE : SW_SHOW);
    UpdateWindow(hwnd);

    StandaloneApp app(hwnd, inputState, opts);
    if (!app.Initialize())
    {
        app.Shutdown();
        DestroyWindow(hwnd);
        return 1;
    }

    int exitCode = opts.smokeTest ? app.RunSmokeTestLoop() : app.RunInteractiveLoop();

    app.Shutdown();
    if (IsWindow(hwnd))
    {
        DestroyWindow(hwnd);
    }
    return exitCode;
}

int WINAPI WinMain(HINSTANCE, HINSTANCE, LPSTR, int)
{
    return main(__argc, __argv);
}


/*
    This is a SampVoice project file
    Developer: CyberMor <cyber.mor.2020@gmail.ru>

    See more here https://github.com/CyberMor/sampvoice

    Copyright (c) Daniel (CyberMor) 2020 All rights reserved
*/

#include "SpeakerList.h"

#include <cassert>
#include <cmath>
#include <cstdio>
#include <algorithm>

#include <game/CPed.h>
#include <game/CSprite.h>
#include <game/CCamera.h>
#include <util/ImGuiUtil.h>
#include <util/GameUtil.h>
#include <util/Logger.h>
#include <util/Render.h>

#include "PluginConfig.h"

bool SpeakerList::Init(IDirect3DDevice9* const pDevice, const AddressesBase& addrBase,
    const Resource& rSpeakerIcon, const Resource& rMutedIcon, const Resource& rSpeakerFont) noexcept
{
    if (pDevice == nullptr)
        return false;

    if (SpeakerList::initStatus || !ImGuiUtil::IsInited())
        return false;

    try
    {
        SpeakerList::tSpeakerIcon = MakeTexture(pDevice, rSpeakerIcon);
        SpeakerList::tMutedIcon = MakeTexture(pDevice, rMutedIcon);
    }
    catch (const std::exception& exception)
    {
        Logger::LogToFile("[sv:err:speakerlist:init] : failed to create speaker icon");
        SpeakerList::tSpeakerIcon.reset();
        SpeakerList::tMutedIcon.reset();
        return false;
    }

    Memory::ScopeExit iconResetScope { [] {
        SpeakerList::tSpeakerIcon.reset();
        SpeakerList::tMutedIcon.reset();
    } };

    {
        float varFontSize { 0.f };

        if (!Render::ConvertBaseYValueToScreenYValue(kBaseFontSize, varFontSize))
        {
            Logger::LogToFile("[sv:err:speakerlist:init] : failed to convert font size");
            return false;
        }

        ImFontConfig fontCfg;
        fontCfg.FontDataOwnedByAtlas = false;

        SpeakerList::pSpeakerFont = ImGui::GetIO().Fonts->AddFontFromMemoryTTF(rSpeakerFont.GetDataPtr(),
            rSpeakerFont.GetDataSize(), varFontSize, &fontCfg, ImGui::GetIO().Fonts->GetGlyphRangesCyrillic());

        if (SpeakerList::pSpeakerFont == nullptr)
        {
            Logger::LogToFile("[sv:err:speakerlist:init] : failed to create speaker font");
            return false;
        }
    }

    if (!PluginConfig::IsSpeakerLoaded())
    {
        PluginConfig::SetSpeakerLoaded(true);
        SpeakerList::ResetConfigs();
    }

    iconResetScope.Release();

    SpeakerList::initStatus = true;
    SpeakerList::SyncConfigs();

    return true;
}

void SpeakerList::Free() noexcept
{
    if (!SpeakerList::initStatus)
        return;

    SpeakerList::tSpeakerIcon.reset();
    SpeakerList::tMutedIcon.reset();
    SpeakerList::pSpeakerFont = nullptr;

    SpeakerList::initStatus = false;
}

void SpeakerList::Show() noexcept
{
    SpeakerList::showStatus = true;
}

bool SpeakerList::IsShowed() noexcept
{
    return SpeakerList::showStatus;
}

void SpeakerList::Hide() noexcept
{
    SpeakerList::showStatus = false;
}

static void DrawPedBellyIcon(SAMP::CPlayerPool* const pPlayerPool, const WORD playerId,
    const TexturePtr& icon, const float kBaseIconSize) noexcept
{
    if (icon == nullptr || !GameUtil::IsPlayerVisible(playerId))
        return;

    const auto pPlayer = pPlayerPool->GetPlayer(playerId);
    if (pPlayer == nullptr) return;
    const auto pPlayerPed = pPlayer->m_pPed;
    if (pPlayerPed == nullptr) return;
    const auto pGamePed = pPlayerPed->m_pGamePed;
    if (pGamePed == nullptr) return;

    const float distanceToCamera = (TheCamera.GetPosition() - pGamePed->GetPosition()).Magnitude();
    if (distanceToCamera <= 0.1f) return;

    float vSpeakerIconSize { 0.f };
    if (!Render::ConvertBaseYValueToScreenYValue(kBaseIconSize, vSpeakerIconSize))
        return;

    vSpeakerIconSize *= PluginConfig::GetSpeakerIconScale();
    vSpeakerIconSize *= 5.f / distanceToCamera;

    float width, height;
    RwV3d playerPos, screenPos;

    pGamePed->GetBonePosition(playerPos, 2, false);
    playerPos.z += 0.04f;

    if (CSprite::CalcScreenCoors(playerPos, &screenPos, &width, &height, true, true))
    {
        screenPos.x -= vSpeakerIconSize / 2.f;
        screenPos.y -= vSpeakerIconSize / 2.f;

        const float addX = PluginConfig::GetSpeakerIconOffsetX() * 5.f / distanceToCamera;
        const float addY = PluginConfig::GetSpeakerIconOffsetY() * 5.f / distanceToCamera;

        icon->Draw(screenPos.x + addX, screenPos.y + addY,
            vSpeakerIconSize, vSpeakerIconSize, -1, 0.f);
    }
}

static void DrawShadowBoldText(ImDrawList* const drawList, ImFont* const font, const float fontSize,
    const ImVec2& pos, const DWORD rgbColor, const DWORD alphaByte, const char* const text) noexcept
{
    const DWORD outlineAlpha = static_cast<DWORD>(static_cast<float>(alphaByte) * 0.80f);
    const ImU32 outlineCol = outlineAlpha << 24;
    const ImU32 shadowCol = alphaByte << 24;
    const ImU32 textCol = (rgbColor & 0x00ffffff) | (alphaByte << 24);

    drawList->AddText(font, fontSize, { pos.x - 1.0f, pos.y }, outlineCol, text);
    drawList->AddText(font, fontSize, { pos.x + 1.0f, pos.y }, outlineCol, text);
    drawList->AddText(font, fontSize, { pos.x, pos.y - 1.0f }, outlineCol, text);
    drawList->AddText(font, fontSize, { pos.x, pos.y + 1.0f }, outlineCol, text);
    drawList->AddText(font, fontSize, { pos.x + 1.0f, pos.y + 1.0f }, shadowCol, text);
    drawList->AddText(font, fontSize, { pos.x + 2.0f, pos.y + 2.0f }, shadowCol, text);
    drawList->AddText(font, fontSize, pos, textCol, text);
}

void SpeakerList::Render()
{
    if (!SpeakerList::initStatus || !SpeakerList::showStatus)
        return;

    const auto pNetGame = SAMP::pNetGame();
    if (pNetGame == nullptr) return;

    const auto pPlayerPool = pNetGame->GetPlayerPool();
    if (pPlayerPool == nullptr) return;

    float vLeftIndent { 0.f }, vScrWidth { 0.f }, vScrHeight { 0.f };

    if (!Render::ConvertBaseXValueToScreenXValue(kBaseLeftIndent, vLeftIndent)) return;
    if (!Render::GetScreenSize(vScrWidth, vScrHeight)) return;

    if (!ImGuiUtil::BeginRender()) return;

    const ImVec2 vWindowPadding { 2, 4 };
    const ImVec2 vFramePadding { 2, 5 };

    ImGui::PushFont(SpeakerList::pSpeakerFont);

    const float vLineStep = ImGui::GetTextLineHeight() + vFramePadding.y;
    const float vWidth = vScrWidth * 0.45f;
    const float vHeight = 2.f * vWindowPadding.y + (kBaseLinesCount * vLineStep);

    const float vPosX = vLeftIndent;
    const float vPosY = vScrHeight * 0.42f;

    ImGui::SetNextWindowPos({ vPosX, vPosY });
    ImGui::SetNextWindowSize({ vWidth, vHeight });

    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, vFramePadding);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, vWindowPadding);

    if (ImGui::Begin("speakerListWindow", nullptr,
        ImGuiWindowFlags_NoCollapse |
        ImGuiWindowFlags_NoFocusOnAppearing |
        ImGuiWindowFlags_NoTitleBar |
        ImGuiWindowFlags_NoBackground |
        ImGuiWindowFlags_NoSavedSettings |
        ImGuiWindowFlags_NoScrollbar |
        ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoResize |
        ImGuiWindowFlags_NoInputs))
    {
        ImDrawList* const drawList = ImGui::GetWindowDrawList();
        const float fontSize = SpeakerList::pSpeakerFont->FontSize;
        const DWORD nowTick = GetTickCount();

        int curTextLine { 0 };

        for (WORD playerId { 0 }; playerId < MAX_PLAYERS; ++playerId)
        {
            const bool isSpeaking = !SpeakerList::playerStreams[playerId].empty();
            const bool hasMutedEntry = SpeakerList::mutedPlayerSinceTick[playerId] != 0;

            if (!isSpeaking && !hasMutedEntry)
                continue;

            if (!pPlayerPool->IsConnected(playerId))
            {
                SpeakerList::OnPlayerDisconnect(playerId);
                continue;
            }

            const auto playerName = pPlayerPool->GetName(playerId);
            if (playerName == nullptr)
            {
                SpeakerList::playerStreams[playerId].clear();
                SpeakerList::mutedPlayerSinceTick[playerId] = 0;
                continue;
            }

            bool isMutedTalking = false;
            if (!isSpeaking && hasMutedEntry)
            {
                if (pPlayerPool->GetPlayer(playerId) == nullptr)
                    SpeakerList::mutedPlayerSinceTick[playerId] = 0;
                else if (nowTick - SpeakerList::mutedPlayerSinceTick[playerId] < 15000)
                    isMutedTalking = true;
                else
                    SpeakerList::mutedPlayerSinceTick[playerId] = 0;
            }

            if (!isSpeaking && !isMutedTalking)
                continue;

            if (isSpeaking)
            {
                DrawPedBellyIcon(pPlayerPool, playerId, SpeakerList::tSpeakerIcon, kBaseIconSize);
            }
            else if (isMutedTalking)
            {
                DrawPedBellyIcon(pPlayerPool, playerId, SpeakerList::tSpeakerIcon, kBaseIconSize);
                DrawPedBellyIcon(pPlayerPool, playerId, SpeakerList::tMutedIcon, kBaseIconSize);
            }

            if ((isSpeaking || isMutedTalking) && curTextLine < kBaseLinesCount)
            {
                const DWORD alphaByte = static_cast<DWORD>((1.f - static_cast<float>(curTextLine) /
                    static_cast<float>(kBaseLinesCount)) * 255.f);

                const float lineX = vPosX + vWindowPadding.x;
                const float lineY = vPosY + vWindowPadding.y + static_cast<float>(curTextLine) * vLineStep;

                const float lineHeight = ImGui::GetTextLineHeight();
                const float iconSz = std::round(lineHeight * 0.92f);
                const float iconY = lineY + (lineHeight - iconSz) * 0.5f;

                if (SpeakerList::tSpeakerIcon != nullptr && SpeakerList::tSpeakerIcon->GetTexture() != nullptr)
                {
                    const ImU32 iconShadowCol = IM_COL32(0, 0, 0, static_cast<DWORD>(static_cast<float>(alphaByte) * 0.85f));
                    const ImU32 iconCol = IM_COL32(255, 255, 255, alphaByte);
                    drawList->AddImage(SpeakerList::tSpeakerIcon->GetTexture(),
                        { lineX + 1.0f, iconY + 1.0f }, { lineX + iconSz + 1.0f, iconY + iconSz + 1.0f },
                        { 0.f, 0.f }, { 1.f, 1.f }, iconShadowCol);
                    drawList->AddImage(SpeakerList::tSpeakerIcon->GetTexture(),
                        { lineX, iconY }, { lineX + iconSz, iconY + iconSz },
                        { 0.f, 0.f }, { 1.f, 1.f }, iconCol);

                    if (isMutedTalking && SpeakerList::tMutedIcon != nullptr && SpeakerList::tMutedIcon->GetTexture() != nullptr)
                    {
                        drawList->AddImage(SpeakerList::tMutedIcon->GetTexture(),
                            { lineX, iconY }, { lineX + iconSz, iconY + iconSz },
                            { 0.f, 0.f }, { 1.f, 1.f }, iconCol);
                    }
                }

                const float textX = lineX + iconSz + 6.f;

                char nickBuf[64];
                const bool isHiddenName = SpeakerList::hiddenNamePlayers[playerId] ||
                    (_strnicmp(playerName, "Game_master", 11) == 0);
                if (isHiddenName)
                {
                    std::snprintf(nickBuf, sizeof(nickBuf), "\xD0\x98\xD0\xB3\xD1\x80\xD0\xBE\xD0\xB2\xD0\xBE\xD0\xB9 \xD0\xBC\xD0\xB0\xD1\x81\xD1\x82\xD0\xB5\xD1\x80");
                }
                else
                {
                    std::snprintf(nickBuf, sizeof(nickBuf), "%s [%hu]", playerName, playerId);
                }
                DrawShadowBoldText(drawList, SpeakerList::pSpeakerFont, fontSize,
                    { textX, lineY }, 0x00ffffff, alphaByte, nickBuf);

                float cursorX = textX + SpeakerList::pSpeakerFont->CalcTextSizeA(fontSize, FLT_MAX, 0.f, nickBuf).x + 8.f;

                for (const auto& streamInfo : SpeakerList::playerStreams[playerId])
                {
                    if (streamInfo.second.GetColor() == NULL)
                        continue;

                    char tagBuf[96];
                    std::snprintf(tagBuf, sizeof(tagBuf), "[%s]", streamInfo.second.GetName().c_str());
                    DrawShadowBoldText(drawList, SpeakerList::pSpeakerFont, fontSize,
                        { cursorX, lineY }, streamInfo.second.GetColor(), alphaByte, tagBuf);
                    cursorX += SpeakerList::pSpeakerFont->CalcTextSizeA(fontSize, FLT_MAX, 0.f, tagBuf).x + 6.f;
                }

                ++curTextLine;
            }
        }

        ImGui::End();
    }

    ImGui::PopStyleVar(2);
    ImGui::PopFont();

    ImGuiUtil::EndRender();
}

int SpeakerList::GetSpeakerIconOffsetX() noexcept
{
    return PluginConfig::GetSpeakerIconOffsetX();
}

int SpeakerList::GetSpeakerIconOffsetY() noexcept
{
    return PluginConfig::GetSpeakerIconOffsetY();
}

float SpeakerList::GetSpeakerIconScale() noexcept
{
    return PluginConfig::GetSpeakerIconScale();
}

void SpeakerList::SetSpeakerIconOffsetX(const int speakerIconOffsetX) noexcept
{
    PluginConfig::SetSpeakerIconOffsetX(std::clamp(speakerIconOffsetX, -500, 500));
}

void SpeakerList::SetSpeakerIconOffsetY(const int speakerIconOffsetY) noexcept
{
    PluginConfig::SetSpeakerIconOffsetY(std::clamp(speakerIconOffsetY, -500, 500));
}

void SpeakerList::SetSpeakerIconScale(const float speakerIconScale) noexcept
{
    PluginConfig::SetSpeakerIconScale(std::clamp(speakerIconScale, 0.2f, 2.f));
}

void SpeakerList::SyncConfigs() noexcept
{
    SpeakerList::SetSpeakerIconOffsetX(PluginConfig::GetSpeakerIconOffsetX());
    SpeakerList::SetSpeakerIconOffsetY(PluginConfig::GetSpeakerIconOffsetY());
    SpeakerList::SetSpeakerIconScale(PluginConfig::GetSpeakerIconScale());
}

void SpeakerList::ResetConfigs() noexcept
{
    PluginConfig::SetSpeakerIconOffsetX(PluginConfig::kDefValSpeakerIconOffsetX);
    PluginConfig::SetSpeakerIconOffsetY(PluginConfig::kDefValSpeakerIconOffsetY);
    PluginConfig::SetSpeakerIconScale(PluginConfig::kDefValSpeakerIconScale);
}

void SpeakerList::OnSpeakerPlay(const Stream& stream, const WORD speaker) noexcept
{
    if (speaker != std::clamp<WORD>(speaker, 0, MAX_PLAYERS - 1))
        return;

    SpeakerList::playerStreams[speaker][(Stream*)(&stream)] = stream.GetInfo();
}

void SpeakerList::OnSpeakerStop(const Stream& stream, const WORD speaker) noexcept
{
    if (speaker != std::clamp<WORD>(speaker, 0, MAX_PLAYERS - 1))
        return;

    SpeakerList::playerStreams[speaker].erase((Stream*)(&stream));
}

void SpeakerList::OnStreamRemove(const Stream& stream) noexcept
{
    auto* const streamPtr = const_cast<Stream*>(&stream);
    for (auto& s : SpeakerList::playerStreams)
        s.erase(streamPtr);
}

void SpeakerList::OnPlayerDisconnect(const WORD playerId) noexcept
{
    if (playerId >= MAX_PLAYERS)
        return;

    SpeakerList::playerStreams[playerId].clear();
    SpeakerList::mutedPlayerSinceTick[playerId] = 0;
    SpeakerList::hiddenNamePlayers[playerId] = false;
}

void SpeakerList::SetPlayerMutedTalk(const WORD playerId, const bool active) noexcept
{
    if (playerId >= MAX_PLAYERS)
        return;

    SpeakerList::mutedPlayerSinceTick[playerId] = active ? GetTickCount() : 0;
}

void SpeakerList::SetPlayerHideName(const WORD playerId, const bool hidden) noexcept
{
    if (playerId >= MAX_PLAYERS)
        return;

    SpeakerList::hiddenNamePlayers[playerId] = hidden;
}

void SpeakerList::ResetAll() noexcept
{
    for (auto& s : SpeakerList::playerStreams)
        s.clear();
    SpeakerList::mutedPlayerSinceTick.fill(0);
    SpeakerList::hiddenNamePlayers.fill(false);
}

bool SpeakerList::initStatus { false };
bool SpeakerList::showStatus { false };

ImFont* SpeakerList::pSpeakerFont { nullptr };
TexturePtr SpeakerList::tSpeakerIcon { nullptr };
TexturePtr SpeakerList::tMutedIcon { nullptr };

std::array<std::unordered_map<Stream*, StreamInfo>, MAX_PLAYERS> SpeakerList::playerStreams;
std::array<DWORD, MAX_PLAYERS> SpeakerList::mutedPlayerSinceTick {};
std::array<bool, MAX_PLAYERS> SpeakerList::hiddenNamePlayers {};

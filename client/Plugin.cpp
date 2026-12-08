/*
    This is a SampVoice project file
    Developer: CyberMor <cyber.mor.2020@gmail.ru>

    See more here https://github.com/CyberMor/sampvoice

    Copyright (c) Daniel (CyberMor) 2020 All rights reserved
*/

#include "Plugin.h"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstring>
#include <vector>

#include <game/CRadar.h>
#include <game/CWorld.h>
#include <game/CSprite.h>
#include <samp/CInput.h>
#include <samp/CScoreboard.h>
#include <util/Path.h>
#include <util/GameUtil.h>
#include <util/ImGuiUtil.h>
#include <util/KeyFilter.h>
#include <util/RakNet.h>
#include <util/Logger.h>
#include <util/Timer.h>

#include "Record.h"
#include "Playback.h"
#include "Network.h"
#include "BlackList.h"
#include "PluginConfig.h"
#include "MicroIcon.h"
#include "SpeakerList.h"
#include "PluginMenu.h"
#include "GlobalStream.h"
#include "StreamAtPoint.h"
#include "StreamAtVehicle.h"
#include "StreamAtPlayer.h"
#include "StreamAtObject.h"
#include "Header.h"

#define FontResource IDR_FONT1, RT_FONT
#define LogoIconResource IDB_PNG1, "PNG"
#define BlurShaderResource IDR_HLSL1, "HLSL"
#define PassiveMicroIconResource IDB_PNG4, "PNG"
#define ActiveMicroIconResource IDB_PNG2, "PNG"
#define MutedMicroIconResource IDB_PNG3, "PNG"
#define SpeakerIconResource IDB_PNG5, "PNG"
#define MutedSlashIconResource IDB_PNG6, "PNG"

bool Plugin::OnPluginLoad(const HMODULE hModule) noexcept
{
    if (hModule == nullptr)
        return false;

    Plugin::pModuleHandle = hModule;

    if (!Logger::Init(Path() / SV::kLogFileName))
        return false;

    if (!Render::Init())
    {
        Logger::LogToFile("[sv:err:plugin] : failed to init render module");
        Logger::Free();
        return false;
    }

    Render::AddDeviceInitCallback(Plugin::OnDeviceInit);
    Render::AddBeforeResetCallback(Plugin::OnBeforeReset);
    Render::AddRenderCallback(Plugin::OnRender);
    Render::AddAfterResetCallback(Plugin::OnAfterReset);
    Render::AddDeviceFreeCallback(Plugin::OnDeviceFree);

    return true;
}

bool Plugin::OnSampLoad(const HMODULE hModule) noexcept
{
    Plugin::pAddresses = MakeAddressesBase(reinterpret_cast<DWORD>(hModule));

    if (!PluginConfig::Load(Path() / SV::kConfigFileName))
    {
        Logger::LogToFile("[sv:err:plugin] : failed to load configs");
    }

    if (!Samp::Init(*Plugin::pAddresses))
    {
        Logger::LogToFile("[sv:err:plugin] : failed to init samp");
        Render::Free();
        Logger::Free();
        return false;
    }

    Samp::AddLoadCallback(Plugin::OnInitGame);
    Samp::AddExitCallback(Plugin::OnExitGame);

    if (!Network::Init(*Plugin::pAddresses))
    {
        Logger::LogToFile("[sv:err:plugin] : failed to init network");
        Samp::Free();
        Render::Free();
        Logger::Free();
        return false;
    }

    Network::AddConnectCallback(Plugin::ConnectHandler);
    Network::AddSvConnectCallback(Plugin::PluginConnectHandler);
    Network::AddSvInitCallback(Plugin::PluginInitHandler);
    Network::AddDisconnectCallback(Plugin::DisconnectHandler);

    if (!Playback::Init(*Plugin::pAddresses))
    {
        Logger::LogToFile("[sv:err:plugin] : failed to init playback");
        Network::Free();
        Samp::Free();
        Render::Free();
        Logger::Free();
        return false;
    }

    return true;
}

void Plugin::OnInitGame() noexcept
{
    Logger::LogToFile("[sv:dbg:plugin] : OnInitGame enter");
    Plugin::drawRadarHook = MakeCallHook(0x58FC53, Plugin::DrawRadarHook);

    GameUtil::DisableAntiCheat(*Plugin::pAddresses);

    SpeakerList::Show();
    MicroIcon::Show();
    Logger::LogToFile("[sv:dbg:plugin] : OnInitGame done");
}

void Plugin::OnExitGame() noexcept
{
    Network::Free();

    Plugin::streamTable.clear();
    SpeakerList::ResetAll();

    Record::Free();
    Playback::Free();

    PluginConfig::Save(Path() / SV::kConfigFileName);
    BlackList::Free();

    Render::Free();
    Logger::Free();
}

void Plugin::MainLoop()
{
    if (!Samp::IsLoaded()) return;

    if (Plugin::gameStatus && !GameUtil::IsGameActive())
    {
        Logger::LogToFile("[sv:dbg:plugin] : game paused");

        for (const auto& stream : Plugin::streamTable)
            stream.second->Reset();

        Plugin::toggleActive = false;
        Plugin::StopTransmit(false);
        Plugin::SetMutedTalkActive(false);
        KeyFilter::ReleaseAllKeys();
        Plugin::gameStatus = false;
    }
    else if (!Plugin::gameStatus && GameUtil::IsGameActive())
    {
        Logger::LogToFile("[sv:dbg:plugin] : game resumed");

        for (const auto& stream : Plugin::streamTable)
            stream.second->Reset();

        Plugin::gameStatus = true;
    }

    while (const auto controlPacket = Network::ReceiveControlPacket())
    {
        Plugin::ControlPacketHandler(*&*controlPacket);
    }

    if (Plugin::pendingClientSync)
    {
        Plugin::pendingClientSync = false;
        Plugin::SendClientStateToServer();
    }

    while (const auto voicePacket = Network::ReceiveVoicePacket())
    {
        const auto& voicePacketRef = *voicePacket;

        if (BlackList::IsPlayerBlocked(voicePacketRef->sender))
            continue;

        const auto iter = Plugin::streamTable.find(voicePacketRef->stream);
        if (iter == Plugin::streamTable.end()) continue;

        iter->second->Push(*&voicePacketRef);
    }

    for (const auto& stream : Plugin::streamTable)
        stream.second->Tick();

    Playback::Tick();
    Record::Tick();

    KeyEvent keyEvent;

    while (KeyFilter::PopEvent(keyEvent))
    {
        const int mode = PluginConfig::GetInputMode();

        if (mode == 2)
            continue;

        if (mode == 0)
        {
            if (keyEvent.isPressed)
            {
                Logger::LogToFile("[sv:dbg:plugin] : toggle key(%hhx) pressed", keyEvent.keyId);

                if (!Record::GetMicroEnable() || Plugin::recordBusy)
                    continue;

                if (Plugin::muteStatus)
                {
                    Plugin::SetMutedTalkActive(!Plugin::mutedTalkSent);
                    continue;
                }

                if (!Plugin::toggleActive)
                {
                    Plugin::toggleActive = true;
                    Plugin::StartTransmit(keyEvent.keyId);
                }
                else
                {
                    Plugin::toggleActive = false;
                    Plugin::StopTransmit(true);
                }
            }
            continue;
        }

        if (keyEvent.isPressed)
        {
            Logger::LogToFile("[sv:dbg:plugin] : activation key(%hhx) pressed", keyEvent.keyId);

            if (!Record::GetMicroEnable()) continue;

            if (!Plugin::recordBusy && !Plugin::recordStatus && keyEvent.activeKeys == 1)
            {
                if (!Plugin::muteStatus)
                {
                    Plugin::StartTransmit(keyEvent.keyId);
                }
                else
                {
                    Plugin::SetMutedTalkActive(true);
                }
            }
            else if (!Plugin::muteStatus)
            {
                SV::PressKeyPacket pressKeyPacket {};
                pressKeyPacket.keyId = keyEvent.keyId;
                Network::SendControlPacket(SV::ControlPacketType::pressKey, &pressKeyPacket, sizeof(pressKeyPacket));
            }
        }
        else
        {
            Logger::LogToFile("[sv:dbg:plugin] : activation key(%hhx) released", keyEvent.keyId);

            if (!Record::GetMicroEnable()) continue;

            if (!Plugin::recordBusy && !keyEvent.activeKeys)
            {
                if (Plugin::recordStatus)
                {
                    Plugin::StopTransmit(true);
                }
                else if (Plugin::muteStatus)
                {
                    Plugin::SetMutedTalkActive(false);
                }
            }
            else if (!Plugin::muteStatus)
            {
                SV::ReleaseKeyPacket releaseKeyPacket {};
                releaseKeyPacket.keyId = keyEvent.keyId;
                Network::SendControlPacket(SV::ControlPacketType::releaseKey, &releaseKeyPacket, sizeof(releaseKeyPacket));
            }
        }
    }

    float frameRms { 0.f };
    BYTE frameBuffer[Network::kMaxVoiceDataSize];

    constexpr float kRmsFloor = 0.002f;
    constexpr float kRmsSpan = 0.118f;

    while (Record::ReadFrame(frameRms))
    {
        if (Plugin::voiceUiOpen && Record::GetMicroEnable())
        {
            const float norm = std::clamp((frameRms - kRmsFloor) / kRmsSpan, 0.f, 1.f);
            const float rawPct = (frameRms > kRmsFloor) ? (std::powf(norm, 1.f / 1.8f) * 100.f) : 0.f;
            Plugin::vadUiSmoothedLevel = (std::max)(rawPct, Plugin::vadUiSmoothedLevel * 0.72f);

            const DWORD nowLvl = GetTickCount();
            if (nowLvl - Plugin::lastVoiceLevelTick >= 55)
            {
                Plugin::lastVoiceLevelTick = nowLvl;
                SV::VoiceLevelPacket lvlPkt {};
                lvlPkt.level = static_cast<UINT8>(std::clamp<int>(
                    static_cast<int>(std::lroundf(Plugin::vadUiSmoothedLevel)), 0, 100));
                Network::SendControlPacket(SV::ControlPacketType::voiceLevel, &lvlPkt, sizeof(lvlPkt));
            }
        }

        if (PluginConfig::GetInputMode() == 2 && !Plugin::recordBusy)
        {
            if (!Record::GetMicroEnable() || Plugin::voiceUiOpen)
            {
                if (Plugin::recordStatus)
                    Plugin::StopTransmit(false);
                if (Plugin::mutedTalkSent)
                    Plugin::SetMutedTalkActive(false);
            }
            else
            {
                const float normSens = static_cast<float>(std::clamp(PluginConfig::GetSensitivity(), 0, 100)) / 100.f;
                const float threshold = kRmsFloor + kRmsSpan * std::powf(normSens, 1.8f);
                const DWORD now = GetTickCount();

                if (Plugin::muteStatus)
                {
                    if (Plugin::recordStatus)
                        Plugin::StopTransmit(false);
                    if (frameRms >= threshold)
                    {
                        Plugin::vadLastVoiceTick = now;
                        Plugin::SetMutedTalkActive(true);
                    }
                    else if (Plugin::mutedTalkSent && (now - Plugin::vadLastVoiceTick >= 450))
                    {
                        Plugin::SetMutedTalkActive(false);
                    }
                }
                else
                {
                    if (Plugin::mutedTalkSent)
                        Plugin::SetMutedTalkActive(false);

                    if (frameRms >= threshold)
                    {
                        Plugin::vadLastVoiceTick = now;
                        if (!Plugin::recordStatus)
                            Plugin::StartTransmit(PluginConfig::GetTalkKey());
                    }
                    else if (Plugin::recordStatus && (now - Plugin::vadLastVoiceTick >= 450))
                    {
                        Plugin::StopTransmit(false);
                    }
                }
            }
        }

        if (Plugin::recordStatus || Record::IsRecording())
        {
            if (const auto frameSize = Record::EncodeFrame(frameBuffer, sizeof(frameBuffer)))
            {
                if (!Network::SendVoicePacket(frameBuffer, frameSize))
                    Logger::LogToFile("[sv:err:plugin] : failed to send voice packet (wsaErr:%d)", WSAGetLastError());
                else
                {
                    static bool loggedFirstVoiceTx = false;
                    if (!loggedFirstVoiceTx)
                    {
                        loggedFirstVoiceTx = true;
                        Logger::LogToFile("[sv:dbg:plugin:tx] : first voice packet sent (bytes:%u)", frameSize);
                    }
                }
            }

            if (!Plugin::recordStatus)
            {
                Record::StopRecording();
                Network::EndSequence();
            }
        }
    }
}

void Plugin::ConnectHandler(const std::string& serverIp, const WORD serverPort)
{
    Plugin::blacklistFilePath = static_cast<const std::string&>(Path() /
        "svblacklist_" + serverIp + "_" + std::to_string(serverPort) + ".txt");

    if (!BlackList::Load(Plugin::blacklistFilePath))
        Logger::LogToFile("[sv:err:plugin] : failed to open blacklist file");
    if (!BlackList::Init(*Plugin::pAddresses))
        Logger::LogToFile("[sv:err:plugin] : failed to init blacklist");
}

void Plugin::PluginConnectHandler(SV::ConnectPacket& connectStruct)
{
    connectStruct.signature = SV::kSignature;
    connectStruct.version = SV::kVersion;
    connectStruct.micro = Record::HasMicro();
}

bool Plugin::PluginInitHandler(const SV::PluginInitPacket& initPacket)
{
    Plugin::muteStatus = initPacket.mute;

    if (!Record::Init(initPacket.bitrate))
    {
        Logger::LogToFile("[sv:inf:plugin:packet:init] : failed init record");
    }

    Plugin::pendingClientSync = true;

    return true;
}

void Plugin::ControlPacketHandler(const ControlPacket& controlPacket)
{
    switch (controlPacket.packet)
    {
        case SV::ControlPacketType::muteEnable:
        {
            if (controlPacket.length != 0) break;

            Logger::LogToFile("[sv:dbg:plugin:muteenable]");

            Plugin::muteStatus = true;
            Plugin::toggleActive = false;
            Plugin::recordStatus = false;
            Plugin::recordBusy = false;

            MicroIcon::SwitchToPassiveIcon();
            Record::StopRecording();
            Network::EndSequence();
            KeyFilter::ReleaseAllKeys();
        } break;
        case SV::ControlPacketType::muteDisable:
        {
            if (controlPacket.length != 0) break;

            Logger::LogToFile("[sv:dbg:plugin:mutedisable]");

            Plugin::muteStatus = false;
            Plugin::SetMutedTalkActive(false);
        } break;
        case SV::ControlPacketType::startRecord:
        {
            if (controlPacket.length != 0) break;

            Logger::LogToFile("[sv:dbg:plugin:startrecord]");

            if (Plugin::muteStatus) break;

            Plugin::recordBusy = true;
            Plugin::recordStatus = true;

            Record::StartRecording();
        } break;
        case SV::ControlPacketType::stopRecord:
        {
            if (controlPacket.length != 0) break;

            Logger::LogToFile("[sv:dbg:plugin:stoprecord]");

            if (Plugin::muteStatus) break;

            Plugin::recordStatus = false;
            Plugin::recordBusy = false;
        } break;
        case SV::ControlPacketType::addKey:
        {
            const auto& stData = *reinterpret_cast<const SV::AddKeyPacket*>(controlPacket.data);
            if (controlPacket.length != sizeof(stData)) break;

            Logger::LogToFile("[sv:dbg:plugin:addkey] : keyid(0x%hhx)", stData.keyId);

            KeyFilter::AddKey(stData.keyId);
        } break;
        case SV::ControlPacketType::removeKey:
        {
            const auto& stData = *reinterpret_cast<const SV::RemoveKeyPacket*>(controlPacket.data);
            if (controlPacket.length != sizeof(stData)) break;

            Logger::LogToFile("[sv:dbg:plugin:removekey] : keyid(0x%hhx)", stData.keyId);

            KeyFilter::RemoveKey(stData.keyId);
        } break;
        case SV::ControlPacketType::removeAllKeys:
        {
            if (controlPacket.length) break;

            Logger::LogToFile("[sv:dbg:plugin:removeallkeys]");

            KeyFilter::RemoveAllKeys();
        } break;
        case SV::ControlPacketType::createGStream:
        {
            const auto& stData = *reinterpret_cast<const SV::CreateGStreamPacket*>(controlPacket.data);
            if (controlPacket.length < sizeof(stData)) break;

            Logger::LogToFile("[sv:dbg:plugin:creategstream] : stream(%p), color(0x%x), name(%s)",
                stData.stream, stData.color, stData.color ? stData.name : "");

            const auto& streamPtr = Plugin::streamTable[stData.stream] =
                MakeGlobalStream(stData.color, stData.name);

            streamPtr->AddPlayCallback(SpeakerList::OnSpeakerPlay);
            streamPtr->AddStopCallback(SpeakerList::OnSpeakerStop);
        } break;
        case SV::ControlPacketType::createLPStream:
        {
            const auto& stData = *reinterpret_cast<const SV::CreateLPStreamPacket*>(controlPacket.data);
            if (controlPacket.length < sizeof(stData)) break;

            Logger::LogToFile("[sv:dbg:plugin:createlpstream] : "
                "stream(%p), dist(%.2f), pos(%.2f;%.2f;%.2f), color(0x%x), name(%s)",
                stData.stream, stData.distance, stData.position.x, stData.position.y, stData.position.z,
                stData.color, stData.color ? stData.name : "");

            const auto& streamPtr = Plugin::streamTable[stData.stream] =
                MakeStreamAtPoint(stData.color, stData.name, stData.distance, stData.position);

            streamPtr->AddPlayCallback(SpeakerList::OnSpeakerPlay);
            streamPtr->AddStopCallback(SpeakerList::OnSpeakerStop);
        } break;
        case SV::ControlPacketType::createLStreamAtVehicle:
        {
            const auto& stData = *reinterpret_cast<const SV::CreateLStreamAtPacket*>(controlPacket.data);
            if (controlPacket.length < sizeof(stData)) break;

            Logger::LogToFile("[sv:dbg:plugin:createlstreamatvehicle] : "
                "stream(%p), dist(%.2f), vehicle(%hu), color(0x%x), name(%s)",
                stData.stream, stData.distance, stData.target,
                stData.color, stData.color ? stData.name : "");

            const auto& streamPtr = Plugin::streamTable[stData.stream] =
                MakeStreamAtVehicle(stData.color, stData.name, stData.distance, stData.target);

            streamPtr->AddPlayCallback(SpeakerList::OnSpeakerPlay);
            streamPtr->AddStopCallback(SpeakerList::OnSpeakerStop);
        } break;
        case SV::ControlPacketType::createLStreamAtPlayer:
        {
            const auto& stData = *reinterpret_cast<const SV::CreateLStreamAtPacket*>(controlPacket.data);
            if (controlPacket.length < sizeof(stData)) break;

            Logger::LogToFile("[sv:dbg:plugin:createlstreamatplayer] : "
                "stream(%p), dist(%.2f), player(%hu), color(0x%x), name(%s)",
                stData.stream, stData.distance, stData.target,
                stData.color, stData.color ? stData.name : "");

            const auto& streamPtr = Plugin::streamTable[stData.stream] =
                MakeStreamAtPlayer(stData.color, stData.name, stData.distance, stData.target);

            streamPtr->AddPlayCallback(SpeakerList::OnSpeakerPlay);
            streamPtr->AddStopCallback(SpeakerList::OnSpeakerStop);
        } break;
        case SV::ControlPacketType::createLStreamAtObject:
        {
            const auto& stData = *reinterpret_cast<const SV::CreateLStreamAtPacket*>(controlPacket.data);
            if (controlPacket.length < sizeof(stData)) break;

            Logger::LogToFile("[sv:dbg:plugin:createlstreamatobject] : "
                "stream(%p), dist(%.2f), object(%hu), color(0x%x), name(%s)",
                stData.stream, stData.distance, stData.target,
                stData.color, stData.color ? stData.name : "");

            const auto& streamPtr = Plugin::streamTable[stData.stream] =
                MakeStreamAtObject(stData.color, stData.name, stData.distance, stData.target);

            streamPtr->AddPlayCallback(SpeakerList::OnSpeakerPlay);
            streamPtr->AddStopCallback(SpeakerList::OnSpeakerStop);
        } break;
        case SV::ControlPacketType::updateLStreamDistance:
        {
            const auto& stData = *reinterpret_cast<const SV::UpdateLStreamDistancePacket*>(controlPacket.data);
            if (controlPacket.length != sizeof(stData)) break;

            Logger::LogToFile("[sv:dbg:plugin:updatelpstreamdistance] : stream(%p), dist(%.2f)",
                stData.stream, stData.distance);

            const auto iter = Plugin::streamTable.find(stData.stream);
            if (iter == Plugin::streamTable.end()) break;

            static_cast<LocalStream*>(iter->second.get())->SetDistance(stData.distance);
        } break;
        case SV::ControlPacketType::updateLPStreamPosition:
        {
            const auto& stData = *reinterpret_cast<const SV::UpdateLPStreamPositionPacket*>(controlPacket.data);
            if (controlPacket.length != sizeof(stData)) break;

            Logger::LogToFile("[sv:dbg:plugin:updatelpstreamcoords] : stream(%p), pos(%.2f;%.2f;%.2f)",
                stData.stream, stData.position.x, stData.position.y, stData.position.z);

            const auto iter = Plugin::streamTable.find(stData.stream);
            if (iter == Plugin::streamTable.end()) break;

            static_cast<StreamAtPoint*>(iter->second.get())->SetPosition(stData.position);
        } break;
        case SV::ControlPacketType::deleteStream:
        {
            const auto& stData = *reinterpret_cast<const SV::DeleteStreamPacket*>(controlPacket.data);
            if (controlPacket.length != sizeof(stData)) break;

            Logger::LogToFile("[sv:dbg:plugin:deletestream] : stream(%p)", stData.stream);

            const auto iter = Plugin::streamTable.find(stData.stream);
            if (iter != Plugin::streamTable.end())
            {
                iter->second->Reset();
                SpeakerList::OnStreamRemove(*iter->second);
                Plugin::streamTable.erase(iter);
            }
        } break;
        case SV::ControlPacketType::setStreamParameter:
        {
            const auto& stData = *reinterpret_cast<const SV::SetStreamParameterPacket*>(controlPacket.data);
            if (controlPacket.length != sizeof(stData)) break;

            Logger::LogToFile("[sv:dbg:plugin:streamsetparameter] : stream(%p), parameter(%hhu), value(%.2f)",
                stData.stream, stData.parameter, stData.value);

            const auto iter = Plugin::streamTable.find(stData.stream);
            if (iter == Plugin::streamTable.end()) break;

            iter->second->SetParameter(stData.parameter, stData.value);
        } break;
        case SV::ControlPacketType::slideStreamParameter:
        {
            const auto& stData = *reinterpret_cast<const SV::SlideStreamParameterPacket*>(controlPacket.data);
            if (controlPacket.length != sizeof(stData)) break;

            Logger::LogToFile("[sv:dbg:plugin:streamslideparameter] : "
                "stream(%p), parameter(%hhu), startvalue(%.2f), endvalue(%.2f), time(%u)",
                stData.stream, stData.parameter, stData.startvalue, stData.endvalue, stData.time);

            const auto iter = Plugin::streamTable.find(stData.stream);
            if (iter == Plugin::streamTable.end()) break;

            iter->second->SlideParameter(stData.parameter, stData.startvalue, stData.endvalue, stData.time);
        } break;
        case SV::ControlPacketType::createEffect:
        {
            const auto& stData = *reinterpret_cast<const SV::CreateEffectPacket*>(controlPacket.data);
            if (controlPacket.length < sizeof(stData)) break;

            Logger::LogToFile("[sv:dbg:plugin:effectcreate] : "
                "stream(%p), effect(%p), number(%hhu), priority(%d)",
                stData.stream, stData.effect, stData.number, stData.priority);

            const auto iter = Plugin::streamTable.find(stData.stream);
            if (iter == Plugin::streamTable.end()) break;

            iter->second->EffectCreate(stData.effect, stData.number, stData.priority,
                stData.params, controlPacket.length - sizeof(stData));
        } break;
        case SV::ControlPacketType::deleteEffect:
        {
            const auto& stData = *reinterpret_cast<const SV::DeleteEffectPacket*>(controlPacket.data);
            if (controlPacket.length != sizeof(stData)) break;

            Logger::LogToFile("[sv:dbg:plugin:effectdelete] : stream(%p), effect(%p)",
                stData.stream, stData.effect);

            const auto iter = Plugin::streamTable.find(stData.stream);
            if (iter == Plugin::streamTable.end()) break;

            iter->second->EffectDelete(stData.effect);
        } break;
        case SV::ControlPacketType::applyConfig:
        {
            const auto& stData = *reinterpret_cast<const SV::VoiceConfigPacket*>(controlPacket.data);
            if (controlPacket.length != sizeof(stData)) break;

            Logger::LogToFile("[sv:dbg:plugin:applyconfig] : mode(%hhu), kt(0x%hhx), mv(%hhu), pv(%hu), sens(%hhu), s3d(%hhu), ds(%hhu), dev(%hhd)",
                stData.mode, stData.talkKey, stData.microVolume, stData.playersVolume,
                stData.sensitivity, stData.sound3d, stData.directSound, stData.deviceIndex);

            const int newMode = std::clamp<int>(stData.mode, 0, 2);
            const BYTE newTalkKey = stData.talkKey ? stData.talkKey : PluginConfig::kDefValTalkKey;

            if (newMode != PluginConfig::GetInputMode() || newTalkKey != PluginConfig::GetTalkKey())
            {
                Plugin::toggleActive = false;
                Plugin::StopTransmit(false);
                KeyFilter::ReleaseAllKeys();
            }

            PluginConfig::SetInputMode(newMode);
            PluginConfig::SetTalkKey(newTalkKey);
            PluginConfig::SetRadioKey(stData.radioKey ? stData.radioKey : PluginConfig::kDefValRadioKey);
            Record::SetMicroVolume(stData.microVolume);
            Playback::SetSoundVolume(stData.playersVolume);
            PluginConfig::SetRadioVolume(std::clamp<int>(stData.radioVolume, 0, 200));
            PluginConfig::SetSensitivity(std::clamp<int>(stData.sensitivity, 0, 100));
            Playback::SetSound3D(stData.sound3d != 0);
            Playback::SetDirectSound(stData.directSound != 0);

            if (stData.deviceIndex >= 0 && stData.deviceIndex != Record::GetMicroDevice())
                Record::SetMicroDevice(stData.deviceIndex);

            Record::SetVadMode(newMode == 2);

            for (const auto& stream : Plugin::streamTable)
                stream.second->SyncSoundSettings();

            PluginConfig::Save(Path() / SV::kConfigFileName);
        } break;
        case SV::ControlPacketType::resetConfig:
        {
            if (controlPacket.length != 0) break;

            Logger::LogToFile("[sv:dbg:plugin:resetconfig]");

            Plugin::toggleActive = false;
            Plugin::StopTransmit(false);
            KeyFilter::ReleaseAllKeys();

            PluginConfig::Reset();
            PluginConfig::SetPlaybackLoaded(true); Playback::ResetConfigs(); Playback::SyncConfigs();
            PluginConfig::SetSpeakerLoaded(true); SpeakerList::ResetConfigs(); SpeakerList::SyncConfigs();
            PluginConfig::SetRecordLoaded(true); Record::ResetConfigs(); Record::SyncConfigs();
            PluginConfig::SetMicroLoaded(true); MicroIcon::ResetConfigs(); MicroIcon::SyncConfigs();

            if (!Record::GetDeviceNamesList().empty())
                Record::SetMicroDevice(0);

            for (const auto& stream : Plugin::streamTable)
                stream.second->SyncSoundSettings();

            PluginConfig::Save(Path() / SV::kConfigFileName);
            Plugin::SendClientStateToServer();
        } break;
        case SV::ControlPacketType::voiceUiState:
        {
            const auto& stData = *reinterpret_cast<const SV::VoiceUiStatePacket*>(controlPacket.data);
            if (controlPacket.length != sizeof(stData)) break;

            Plugin::voiceUiOpen = (stData.open != 0);
            Plugin::vadUiSmoothedLevel = 0.f;
            Plugin::lastVoiceLevelTick = 0;
            Record::SetUiOpen(Plugin::voiceUiOpen);

            if (Plugin::voiceUiOpen)
            {
                KeyFilter::ReleaseAllKeys();
                if (PluginConfig::GetInputMode() != 0 && Plugin::recordStatus)
                    Plugin::StopTransmit(false);
                Plugin::SetMutedTalkActive(false);
            }
        } break;
        case SV::ControlPacketType::mutedTalkState:
        {
            const auto& stData = *reinterpret_cast<const SV::MutedTalkPacket*>(controlPacket.data);
            if (controlPacket.length != sizeof(stData)) break;

            SpeakerList::SetPlayerMutedTalk(stData.playerId, stData.active != 0);
        } break;
        case SV::ControlPacketType::playerHideName:
        {
            const auto& stData = *reinterpret_cast<const SV::PlayerHideNamePacket*>(controlPacket.data);
            if (controlPacket.length != sizeof(stData)) break;

            SpeakerList::SetPlayerHideName(stData.playerId, stData.hidden != 0);
        } break;
    }
}

void Plugin::DisconnectHandler()
{
    Plugin::streamTable.clear();
    SpeakerList::ResetAll();

    Plugin::muteStatus = false;
    Plugin::mutedTalkSent = false;
    Plugin::recordStatus = false;
    Plugin::recordBusy = false;
    Plugin::toggleActive = false;
    Plugin::voiceUiOpen = false;
    Plugin::pendingClientSync = false;
    Plugin::vadUiSmoothedLevel = 0.f;
    Plugin::lastVoiceLevelTick = 0;

    MicroIcon::SetPassiveIcon();

    if (!BlackList::Save(Plugin::blacklistFilePath))
        Logger::LogToFile("[sv:err:plugin] : failed to save blacklist file");

    BlackList::Free();
    Record::Free();
}

LRESULT CALLBACK Plugin::WindowProc(const HWND hWnd,
    const UINT uMsg, const WPARAM wParam, const LPARAM lParam)
{
    if (PluginMenu::WindowProc(hWnd, uMsg, wParam, lParam))
        return TRUE;

    const bool chatOpen = Samp::IsLoaded() && SAMP::pInputBox() != nullptr && SAMP::pInputBox()->m_bEnabled;
    const bool blockPress = chatOpen || Plugin::voiceUiOpen;

    switch (uMsg)
    {
        case WM_KEYDOWN:
            if (!blockPress && (lParam & 0x40000000) == 0)
                KeyFilter::PushPressEvent(static_cast<BYTE>(wParam));
            break;
        case WM_KEYUP:
            KeyFilter::PushReleaseEvent(static_cast<BYTE>(wParam));
            break;
    }

    return CallWindowProc(reinterpret_cast<WNDPROC>
        (Plugin::origWndProc), hWnd, uMsg, wParam, lParam);
}

void Plugin::OnDeviceInit(IDirect3D9* const pDirect,
                          IDirect3DDevice9* const pDevice,
                          const D3DPRESENT_PARAMETERS& dParameters)
{
    assert(pDirect);
    assert(pDevice);

    Logger::LogToFile("[sv:dbg:plugin] : OnDeviceInit enter");

    MicroIcon::Init(pDevice,
        Resource(Plugin::pModuleHandle, PassiveMicroIconResource),
        Resource(Plugin::pModuleHandle, ActiveMicroIconResource),
        Resource(Plugin::pModuleHandle, MutedMicroIconResource));
    Logger::LogToFile("[sv:dbg:plugin] : MicroIcon::Init done");

    ImGuiUtil::Init(pDevice);
    Logger::LogToFile("[sv:dbg:plugin] : ImGuiUtil::Init done");

    SpeakerList::Init(pDevice, *Plugin::pAddresses,
        Resource(Plugin::pModuleHandle, SpeakerIconResource),
        Resource(Plugin::pModuleHandle, MutedSlashIconResource),
        Resource(Plugin::pModuleHandle, FontResource));
    Logger::LogToFile("[sv:dbg:plugin] : SpeakerList::Init done");

    PluginMenu::Init(pDevice, *Plugin::pAddresses,
        Resource(Plugin::pModuleHandle, BlurShaderResource),
        Resource(Plugin::pModuleHandle, LogoIconResource),
        Resource(Plugin::pModuleHandle, FontResource));
    Logger::LogToFile("[sv:dbg:plugin] : PluginMenu::Init done");

    Plugin::origWndHandle = dParameters.hDeviceWindow;
    Plugin::origWndProc = GetWindowLong(Plugin::origWndHandle, GWL_WNDPROC);
    SetWindowLong(Plugin::origWndHandle, GWL_WNDPROC,
        reinterpret_cast<LONG>(&Plugin::WindowProc));

    Plugin::gameStatus = GameUtil::IsGameActive();
    Logger::LogToFile("[sv:dbg:plugin] : OnDeviceInit done");
}

void Plugin::OnBeforeReset()
{
    Logger::LogToFile("[sv:dbg:plugin] : OnBeforeReset");
    PluginMenu::Free();
    SpeakerList::Free();
    ImGuiUtil::Free();
    MicroIcon::Free();
}

void Plugin::OnRender()
{
    Timer::Tick();
    Plugin::MainLoop();
    MicroIcon::Update();
    PluginMenu::Update();
    PluginMenu::Render();
}

void Plugin::OnAfterReset(IDirect3DDevice9* const pDevice,
                          const D3DPRESENT_PARAMETERS& dParameters)
{
    assert(pDevice);

    MicroIcon::Init(pDevice,
        Resource(Plugin::pModuleHandle, PassiveMicroIconResource),
        Resource(Plugin::pModuleHandle, ActiveMicroIconResource),
        Resource(Plugin::pModuleHandle, MutedMicroIconResource));

    ImGuiUtil::Init(pDevice);

    SpeakerList::Init(pDevice, *Plugin::pAddresses,
        Resource(Plugin::pModuleHandle, SpeakerIconResource),
        Resource(Plugin::pModuleHandle, MutedSlashIconResource),
        Resource(Plugin::pModuleHandle, FontResource));

    PluginMenu::Init(pDevice, *Plugin::pAddresses,
        Resource(Plugin::pModuleHandle, BlurShaderResource),
        Resource(Plugin::pModuleHandle, LogoIconResource),
        Resource(Plugin::pModuleHandle, FontResource));

    Plugin::gameStatus = GameUtil::IsGameActive();
}

void Plugin::OnDeviceFree()
{
    SetWindowLong(Plugin::origWndHandle, GWL_WNDPROC, Plugin::origWndProc);

    PluginMenu::Free();
    SpeakerList::Free();
    ImGuiUtil::Free();
    MicroIcon::Free();
}

void Plugin::DrawRadarHook()
{
    static_cast<void(*)()>(Plugin::drawRadarHook->callFuncAddr)();

    SpeakerList::Render();
    MicroIcon::Render();
}

void Plugin::SetMutedTalkActive(const bool active) noexcept
{
    if (active) MicroIcon::SwitchToMutedIcon();
    else MicroIcon::SwitchToPassiveIcon();

    if (Plugin::mutedTalkSent == active)
        return;

    Plugin::mutedTalkSent = active;
    SV::MutedTalkPacket pkt {};
    pkt.playerId = 0;
    pkt.active = active ? 1 : 0;
    Network::SendControlPacket(SV::ControlPacketType::mutedTalkState, &pkt, sizeof(pkt));
}

void Plugin::StartTransmit(const BYTE keyId) noexcept
{
    if (Plugin::recordBusy || Plugin::recordStatus || Plugin::muteStatus || !Record::GetMicroEnable())
        return;

    Plugin::recordStatus = true;
    Plugin::activeTalkKey = keyId;
    MicroIcon::SwitchToActiveIcon();
    Record::StartRecording();

    SV::PressKeyPacket pressKeyPacket {};
    pressKeyPacket.keyId = keyId;

    if (!Network::SendControlPacket(SV::ControlPacketType::pressKey, &pressKeyPacket, sizeof(pressKeyPacket)))
        Logger::LogToFile("[sv:err:plugin:starttransmit] : failed to send PressKey packet");
}

void Plugin::StopTransmit(const bool drainLastFrame) noexcept
{
    MicroIcon::SwitchToPassiveIcon();

    if (!Plugin::recordStatus)
        return;

    Plugin::recordStatus = false;

    SV::ReleaseKeyPacket releaseKeyPacket {};
    releaseKeyPacket.keyId = Plugin::activeTalkKey;

    if (!Network::SendControlPacket(SV::ControlPacketType::releaseKey, &releaseKeyPacket, sizeof(releaseKeyPacket)))
        Logger::LogToFile("[sv:err:plugin:stoptransmit] : failed to send ReleaseKey packet");

    if (!drainLastFrame)
    {
        Record::StopRecording();
        Network::EndSequence();
    }
}

void Plugin::SendConfigToServer() noexcept
{
    SV::VoiceConfigPacket cfg {};
    cfg.mode = static_cast<UINT8>(std::clamp(PluginConfig::GetInputMode(), 0, 2));
    cfg.talkKey = PluginConfig::GetTalkKey();
    cfg.radioKey = PluginConfig::GetRadioKey();
    cfg.microVolume = static_cast<UINT8>(std::clamp(PluginConfig::GetMicroVolume(), 0, 100));
    cfg.playersVolume = static_cast<UINT16>(std::clamp(PluginConfig::GetSoundVolume(), 0, 200));
    cfg.radioVolume = static_cast<UINT16>(std::clamp(PluginConfig::GetRadioVolume(), 0, 200));
    cfg.sensitivity = static_cast<UINT8>(std::clamp(PluginConfig::GetSensitivity(), 0, 100));
    cfg.sound3d = PluginConfig::GetSound3D() ? 1 : 0;
    cfg.directSound = PluginConfig::GetDirectSound() ? 1 : 0;
    cfg.deviceIndex = static_cast<INT8>(Record::GetMicroDevice());

    Network::SendControlPacket(SV::ControlPacketType::syncConfig, &cfg, sizeof(cfg));
}

void Plugin::SendClientStateToServer() noexcept
{
    const auto& devNames = Record::GetDeviceNamesList();

    std::string packed;
    UINT8 count { 0 };

    for (const auto& name : devNames)
    {
        if (count >= 16 || packed.size() + name.size() + 2 > 900)
            break;

        if (!packed.empty())
            packed.push_back('\n');

        packed.append(name);
        ++count;
    }

    const WORD packetSize = static_cast<WORD>(sizeof(SV::SyncDevicesPacket) + packed.size() + 1);
    std::vector<BYTE> buf(packetSize, 0);
    auto* pkt = reinterpret_cast<SV::SyncDevicesPacket*>(buf.data());
    pkt->selectedIndex = static_cast<INT8>(Record::GetMicroDevice());
    pkt->count = count;
    if (!packed.empty())
        std::memcpy(pkt->names, packed.data(), packed.size());
    pkt->names[packed.size()] = '\0';

    Network::SendControlPacket(SV::ControlPacketType::syncDevices, buf.data(), packetSize);
    Plugin::SendConfigToServer();
}

HMODULE Plugin::pModuleHandle { NULL };
AddressesBasePtr Plugin::pAddresses { nullptr };

bool Plugin::muteStatus { false };
bool Plugin::mutedTalkSent { false };
bool Plugin::recordStatus { false };
bool Plugin::recordBusy { false };
bool Plugin::toggleActive { false };
bool Plugin::voiceUiOpen { false };
bool Plugin::pendingClientSync { false };
BYTE Plugin::activeTalkKey { 0x58 };
DWORD Plugin::vadLastVoiceTick { 0 };
DWORD Plugin::lastVoiceLevelTick { 0 };
float Plugin::vadUiSmoothedLevel { 0.f };

std::map<DWORD, StreamPtr> Plugin::streamTable;
std::string Plugin::blacklistFilePath;
bool Plugin::gameStatus { false };

LONG Plugin::origWndProc { NULL };
HWND Plugin::origWndHandle { NULL };

Memory::CallHookPtr Plugin::drawRadarHook { nullptr };

#include "LocalStream.h"

#include <audio/bass.h>

#include "PluginConfig.h"

LocalStream::LocalStream(const StreamType type, const D3DCOLOR color,
                         std::string name, const float distance) noexcept
    : Stream(BASS_SAMPLE_3D | BASS_SAMPLE_MUTEMAX, type, color, std::move(name))
    , distance(distance)
{}

void LocalStream::SetDistance(const float distance) noexcept
{
    this->distance = distance;

    const DWORD mode3d = PluginConfig::GetSound3D() ? BASS_3DMODE_NORMAL : BASS_3DMODE_OFF;

    for (const auto& channel : this->GetChannels())
    {
        BASS_ChannelSet3DAttributes(channel->GetHandle(), mode3d,
            this->distance * 0.1f, this->distance, -1, -1, -1);
    }
}

void LocalStream::SyncSoundSettings() noexcept
{
    this->Stream::SyncSoundSettings();

    const DWORD mode3d = PluginConfig::GetSound3D() ? BASS_3DMODE_NORMAL : BASS_3DMODE_OFF;

    for (const auto& channel : this->GetChannels())
    {
        BASS_ChannelSet3DAttributes(channel->GetHandle(), mode3d,
            this->distance * 0.1f, this->distance, -1, -1, -1);
    }
}

void LocalStream::OnChannelCreate(const Channel& channel) noexcept
{
    this->Stream::OnChannelCreate(channel);

    const DWORD mode3d = PluginConfig::GetSound3D() ? BASS_3DMODE_NORMAL : BASS_3DMODE_OFF;

    BASS_ChannelSet3DAttributes(channel.GetHandle(), mode3d,
        this->distance * 0.1f, this->distance, -1, -1, -1);
}

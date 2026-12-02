/*
    This is a SampVoice project file
    Developer: CyberMor <cyber.mor.2020@gmail.ru>

    See more here https://github.com/CyberMor/sampvoice

    Copyright (c) Daniel (CyberMor) 2020 All rights reserved
*/

#pragma once

#include <array>
#include <vector>
#include <string>

#include <audio/bass.h>
#include <audio/opus.h>

#include "Header.h"

class Record {

    Record() = delete;
    ~Record() = delete;
    Record(const Record&) = delete;
    Record(Record&&) = delete;
    Record& operator=(const Record&) = delete;
    Record& operator=(Record&&) = delete;

public:

    static bool Init(DWORD bitrate) noexcept;
    static void Free() noexcept;

    static void Tick() noexcept;
    static bool HasMicro() noexcept;

    static bool StartRecording() noexcept;
    static bool IsRecording() noexcept;
    static void StopRecording() noexcept;

    static bool StartChecking() noexcept;
    static bool IsChecking() noexcept;
    static void StopChecking() noexcept;

    static void SetVadMode(bool vadEnable) noexcept;
    static bool IsVadMode() noexcept;

    static void SetUiOpen(bool open) noexcept;
    static void UpdateCaptureState() noexcept;

    static bool ReadFrame(float& outRms) noexcept;
    static DWORD EncodeFrame(BYTE* bufferPtr, DWORD bufferSize) noexcept;
    static DWORD GetFrame(BYTE* bufferPtr, DWORD bufferSize) noexcept;

    static bool GetMicroEnable() noexcept;
    static int GetMicroVolume() noexcept;
    static int GetMicroDevice() noexcept;

    static void SetMicroEnable(bool microEnable) noexcept;
    static void SetMicroVolume(int microVolume) noexcept;
    static void SetMicroDevice(int deviceIndex) noexcept;

    static void SyncConfigs() noexcept;
    static void ResetConfigs() noexcept;

    static const std::vector<std::string>& GetDeviceNamesList() noexcept;
    static const std::vector<int>& GetDeviceNumbersList() noexcept;

private:

    static bool initStatus;

    static bool checkStatus;
    static bool recordStatus;
    static bool vadMode;
    static bool uiOpen;

    static HRECORD recordChannel;
    static OpusEncoder* encoder;
    static std::array<opus_int16, SV::kFrameSizeInSamples> encBuffer;
    static HSTREAM checkChannel;

    static int usedDeviceIndex;
    static std::vector<std::string> deviceNamesList;
    static std::vector<int> deviceNumbersList;

};

#pragma once

#include <atomic>
#include <memory>
#include "freedv_sanitizers.h"
#include "util/realtime_fp.h"

class IPipelineStep;
struct freedv;

class LegacyModem
{
public:
    explicit LegacyModem(const char* name);
    ~LegacyModem();

    int modemRate() const FREEDV_NONBLOCKING { return modemRate_; }
    int speechRate() const FREEDV_NONBLOCKING { return speechRate_; }
    int txSpeechSamples() const { return txSpeechSamples_; }
    int txModemSamples() const FREEDV_NONBLOCKING { return txModemSamples_; }
    int rxModemSamples() const { return rxModemSamples_; }
    int rxSpeechSamples() const FREEDV_NONBLOCKING { return rxSpeechSamples_; }

    static void prepareAudioThread();
    static void releaseAudioThread();

    IPipelineStep* transmitStep();
    IPipelineStep* receiveStep(std::atomic<int>& sync, std::atomic<float>& snr,
        std::atomic<float>& offset, const realtime_fp<std::atomic<int>*()>& state,
        const realtime_fp<float()>& frequencyOffset);

private:
    struct Close { void operator()(freedv* modem) const; };
    std::unique_ptr<freedv, Close> tx_;
    std::unique_ptr<freedv, Close> rx_;
    int modemRate_, speechRate_, txSpeechSamples_, txModemSamples_, rxModemSamples_, rxSpeechSamples_;
};

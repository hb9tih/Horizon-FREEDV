#include "LegacyModem.h"

#include <algorithm>
#include <cassert>
#include <cstring>
#include <vector>
#include <freedv_api.h>
#include <codec2_alloc.h>
#include <modem_stats.h>
extern "C" {
#include <codec2_cohpsk.h>
}
#include "pipeline/IPipelineStep.h"

namespace
{
int codecMode(const char* name)
{
    if (std::strcmp(name, "700D") == 0) return FREEDV_MODE_700D;
    if (std::strcmp(name, "700E") == 0) return FREEDV_MODE_700E;
    if (std::strcmp(name, "700C") == 0) return FREEDV_MODE_700C;
    if (std::strcmp(name, "800XA") == 0) return FREEDV_MODE_800XA;
    if (std::strcmp(name, "2020") == 0) return FREEDV_MODE_2020;
    assert(std::strcmp(name, "1600") == 0);
    return FREEDV_MODE_1600;
}

// The audio pipeline supplies short fixed-size chunks. Codec2 processes whole
// frames, and the number of RX input samples can change for clock tracking.
class Codec2Step final : public IPipelineStep
{
public:
    Codec2Step(freedv* modem, bool transmit, int inRate, int outRate,
        int maxFrameIn, int maxFrameOut,
        std::atomic<int>* sync = nullptr, std::atomic<float>* snr = nullptr,
        std::atomic<float>* offset = nullptr,
        realtime_fp<std::atomic<int>*()> state = {},
        realtime_fp<float()> frequencyOffset = {})
        : modem_(modem), transmit_(transmit), inRate_(inRate), outRate_(outRate),
          frame_(maxFrameIn), output_(4 * outRate), frameOut_(maxFrameOut),
          complexFrame_(transmit ? 0 : maxFrameIn), shifted_(complexFrame_.size()),
          sync_(sync), snr_(snr), offset_(offset), state_(state), frequencyOffset_(frequencyOffset)
    {
    }

    int getInputSampleRate() const FREEDV_NONBLOCKING override { return inRate_; }
    int getOutputSampleRate() const FREEDV_NONBLOCKING override { return outRate_; }

    short* execute(short* samples, int count, int* produced) FREEDV_NONBLOCKING override
    {
        // Codec2's frame functions use its preallocated bounded allocator.
        FREEDV_BEGIN_VERIFIED_SAFE
        *produced = 0;
        if (transmit_ && count == 0 && filled_ > 0)
        {
            std::fill(frame_.begin() + filled_, frame_.end(), 0);
            freedv_tx(modem_, output_.data(), frame_.data());
            *produced = frameOut_;
            filled_ = 0;
        }

        while (count > 0)
        {
            const int required = transmit_ ? static_cast<int>(frame_.size()) : freedv_nin(modem_);
            assert(required > 0 && required <= static_cast<int>(frame_.size()));
            const int take = std::min(count, required - filled_);
            std::copy_n(samples, take, frame_.data() + filled_);
            filled_ += take;
            count -= take;
            samples += take;

            if (filled_ == required)
            {
                assert(*produced + frameOut_ <= static_cast<int>(output_.size()));
                auto* output = output_.data() + *produced;
                if (transmit_)
                {
                    freedv_tx(modem_, output, frame_.data());
                    *produced += frameOut_;
                }
                else
                {
                    const float tuning = frequencyOffset_();
                    if (tuning == 0)
                    {
                        *produced += freedv_rx(modem_, output, frame_.data());
                    }
                    else
                    {
                        for (int i = 0; i < required; ++i)
                            complexFrame_[i] = {static_cast<float>(frame_[i]), 0};
                        fdmdv_freq_shift_coh(shifted_.data(), complexFrame_.data(), tuning, inRate_, &phase_, required);
                        *produced += freedv_comprx(modem_, output, shifted_.data());
                    }

                    MODEM_STATS stats{};
                    freedv_get_modem_extended_stats(modem_, &stats);
                    sync_->store(stats.sync, std::memory_order_release);
                    snr_->store(stats.snr_est, std::memory_order_release);
                    offset_->store(stats.foff, std::memory_order_release);
                    state_()->store(stats.sync, std::memory_order_release);
                }
                filled_ = 0;
            }
        }
        return output_.data();
        FREEDV_END_VERIFIED_SAFE
    }

    void reset() FREEDV_NONBLOCKING override
    {
        filled_ = 0;
        phase_ = {1, 0};
    }

private:
    freedv* modem_;
    bool transmit_;
    int inRate_, outRate_;
    std::vector<short> frame_, output_;
    int frameOut_, filled_ = 0;
    std::vector<COMP> complexFrame_, shifted_;
    COMP phase_ {1, 0};
    std::atomic<int>* sync_;
    std::atomic<float>* snr_;
    std::atomic<float>* offset_;
    realtime_fp<std::atomic<int>*()> state_;
    realtime_fp<float()> frequencyOffset_;
};
}

LegacyModem::LegacyModem(const char* name)
    : tx_(freedv_open(codecMode(name))), rx_(freedv_open(codecMode(name)))
{
    assert(tx_ && rx_);
    modemRate_ = freedv_get_modem_sample_rate(tx_.get());
    speechRate_ = freedv_get_speech_sample_rate(tx_.get());
    txSpeechSamples_ = freedv_get_n_speech_samples(tx_.get());
    txModemSamples_ = freedv_get_n_nom_modem_samples(tx_.get());
    rxModemSamples_ = freedv_get_n_max_modem_samples(rx_.get());
    rxSpeechSamples_ = freedv_get_n_max_speech_samples(rx_.get());
    freedv_set_squelch_en(rx_.get(), true);
    // FDMDV can stay marked in sync briefly after the carrier drops.
    // Keep its normal 0 dB squelch to avoid decoding the end of the over
    // as a burst of speech. The other modes retain the weak-signal threshold.
    freedv_set_snr_squelch_thresh(rx_.get(), freedv_get_mode(rx_.get()) == FREEDV_MODE_1600 ? 0.f : -30.f);
}

LegacyModem::~LegacyModem() = default;

void LegacyModem::Close::operator()(freedv* modem) const
{
    freedv_close(modem);
}

void LegacyModem::prepareAudioThread()
{
    codec2_initialize_realtime(512 * 1024);
}

void LegacyModem::releaseAudioThread()
{
    codec2_disable_realtime();
}

IPipelineStep* LegacyModem::transmitStep()
{
    return new Codec2Step(tx_.get(), true, speechRate_, modemRate_, txSpeechSamples_, txModemSamples_);
}

IPipelineStep* LegacyModem::receiveStep(std::atomic<int>& sync, std::atomic<float>& snr,
    std::atomic<float>& offset, const realtime_fp<std::atomic<int>*()>& state,
    const realtime_fp<float()>& frequencyOffset)
{
    return new Codec2Step(rx_.get(), false, modemRate_, speechRate_, rxModemSamples_, rxSpeechSamples_,
        &sync, &snr, &offset, state, frequencyOffset);
}



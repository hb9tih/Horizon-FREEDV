    // Simulates sound-card blocks using the production TX and RX steps.
    static bool txSpeechEdgesAllModes()
    {
        const bool at48k = txSpeechEdgesAtRate(48000);
        const bool at44k = txSpeechEdgesAtRate(44100);
        return at48k && at44k;
    }

    static bool txSpeechEdgesAtRate(int rate)
    {
        const int block = rate / 50, pulse = rate * 137 / 1000;
        const auto speech = speechAt(rate, 6);
        if (speech.size() < static_cast<size_t>(rate)) return false;
        size_t loudest = 0;
        double best = 0;
        for (size_t at = 0; at + pulse < speech.size(); at += block)
        {
            double energy = 0;
            for (int i = 0; i < pulse; ++i) energy += double(speech[at + i]) * speech[at + i];
            if (energy > best) { best = energy; loudest = at; }
        }
        std::vector<short> syllable(speech.begin() + loudest, speech.begin() + loudest + pulse);
        for (auto& sample : syllable) sample = std::clamp<int>(2 * sample, -30000, 30000);
        std::vector<short> pair = syllable;
        pair.resize(pair.size() + rate * 9 / 10, 0);
        pair.insert(pair.end(), syllable.begin(), syllable.end());

        auto run = [&](const char* mode, const std::vector<short>& voice, bool two) {
            resetGlobals();
            SoundCardFifos fifos(rate);
            FakeRealtimeHelper helper;
            std::atomic<int> micDone{0}, recDone{0}, radioDone{0};
            const auto hooks = makeHooks(micDone, recDone, radioDone);
            std::vector<short> signal, speaker;
            SoundCardCounts txCounts, rxCounts;
            if (freedvInterface.isRunning()) freedvInterface.stop();
            freedvInterface.start(640, true, false, mode);
            freedvInterface.setReliableText("N0TST");
            bool drained = false;
            {
                TxRxThread tx(true, rate, rate, nullptr, nullptr, hooks);
                tx.initializePipeline_();
                freedvInterface.prepareAudioThread();
                tx.txProcessing_(&helper); // idle RX before the PTT transition
                g_tx = true;
                for (size_t at = 0; at < voice.size(); at += block)
                {
                    int count = std::min<size_t>(block, voice.size() - at);
                    auto sent = soundCardsTurn(g_rxUserdata->infifo2, g_rxUserdata->outfifo1,
                        voice.data() + at, count, [&] { tx.txProcessing_(&helper); }, txCounts);
                    signal.insert(signal.end(), sent.begin(), sent.end());
                }
                endingTx = true;
                for (int tick = 0; tick < 100; ++tick)
                {
                    tx.txProcessing_(&helper);
                    const int count = std::min(block, g_rxUserdata->outfifo1->numUsed());
                    const auto at = signal.size();
                    signal.resize(at + block, 0);
                    g_rxUserdata->outfifo1->read(signal.data() + at, count);
                    if (g_eoo_enqueued && g_rxUserdata->outfifo1->numUsed() == 0)
                    {
                        drained = g_rxUserdata->infifo2->numUsed() == 0;
                        break;
                    }
                }
                freedvInterface.releaseAudioThread();
            }
            resetGlobals();
            freedvInterface.stop();
            freedvInterface.start(640, true, false, mode);
            freedvInterface.setReliableText("N0TST");
            {
                TxRxThread rx(false, rate, rate, nullptr, nullptr, hooks);
                rx.initializePipeline_();
                freedvInterface.prepareAudioThread();
                signal.resize(signal.size() + rate / 2, 0);
                g_State = 0;
                for (size_t at = 0; at < signal.size(); at += block)
                {
                    int count = std::min<size_t>(block, signal.size() - at);
                    auto heard = soundCardsTurn(g_rxUserdata->infifo1, g_rxUserdata->outfifo2,
                        signal.data() + at, count, [&] { rx.rxProcessing_(&helper); }, rxCounts);
                    speaker.insert(speaker.end(), heard.begin(), heard.end());
                }
                freedvInterface.releaseAudioThread();
            }
            const int window = rate / 25;
            std::vector<double> rms;
            for (size_t at = 0; at + window <= speaker.size(); at += window)
            {
                double energy = 0;
                for (int i = 0; i < window; ++i) energy += double(speaker[at + i]) * speaker[at + i];
                rms.push_back(std::sqrt(energy / window));
            }
            // Calls begin with a modulated guard, so look for actual voice
            // after it. Expect the same isolated pulse at the other end
            // about one second later, with a quiet interval in between.
            if (rms.size() < 40 || (two && rms.size() < 59)) return false;
            const auto early = std::max_element(rms.begin() + 18, rms.begin() + 40);
            const int first = static_cast<int>(early - rms.begin());
            const int finalBegin = std::min(first + 20, static_cast<int>(rms.size()));
            const int finalEnd = std::min(first + 33, static_cast<int>(rms.size()));
            const double late = finalBegin < finalEnd ?
                *std::max_element(rms.begin() + finalBegin, rms.begin() + finalEnd) : 0;
            const double quiet = two ? *std::max_element(rms.begin() + first + 8, rms.begin() + first + 18) : 0;
            std::cout << std::endl << "      " << rate << " Hz " << mode << (two ? " pair " : " short ")
                      << " first/last/gap RMS " << (int)*early << "/" << (int)late << "/" << (int)quiet
                      << ", drained " << drained << " ";
            return drained && txCounts.inputOverflows == 0 && rxCounts.inputOverflows == 0 &&
                *early > 300 && (!two || (late > 300 && late > *early * 0.25 && quiet < std::min(*early, late) * 0.5));
        };

        bool result = true;
        for (const auto* mode : FreeDVInterface::Modes)
        {
            result &= run(mode, pair, true);
            result &= run(mode, syllable, false);
        }
        freedvInterface.stop();
        freedvInterface.start(100, false);
        return result;
    }



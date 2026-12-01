#pragma once
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_core/juce_core.h>
#include <array>
#include <atomic>
#include <memory>
#include <vector>

//==============================================================================
// Virtual soundcheck: record every hardware input to disk during a rehearsal, then play the take
// back in place of the live inputs, through the racks, any time. It also plays any multitrack
// recording you drop in, so a show can be built and tested without a console connected.
//
// A "take" is a folder of WAV files named "In 01.wav", "In 02 - Kick.wav" ... The number after "In "
// says which input the file feeds (a multichannel file feeds consecutive inputs starting there).
// Files with other names feed the next free inputs, in name order.
class Soundcheck
{
public:
    static constexpr int kMaxChannels = 64;

    Soundcheck() : writerThread("OpenRack recorder"), readerThread("OpenRack soundcheck reader")
    {
        zeros.setSize(1, 1);
    }

    ~Soundcheck()
    {
        stopRecording();
        unload();
        writerThread.stopThread(2000);
        readerThread.stopThread(2000);
    }

    //==========================================================================
    static juce::File& folderOverride() { static juce::File f; return f; }     // for the self-test

    static juce::File folder()
    {
        if (folderOverride() != juce::File())
        {
            folderOverride().createDirectory();
            return folderOverride();
        }
        auto d = juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory)
                     .getChildFile("OpenRack").getChildFile("soundchecks");
        d.createDirectory();
        return d;
    }

    struct TakeInfo
    {
        juce::File dir;
        juce::String name;
        int numFiles = 0, numChannels = 0;
        double seconds = 0.0, rate = 0.0;
        bool ok = false;
    };

    static juce::Array<juce::File> listTakes()
    {
        juce::Array<juce::File> t = folder().findChildFiles(juce::File::findDirectories, false);
        struct Newest
        {
            static int compareElements(const juce::File& a, const juce::File& b)
            {
                const auto ta = a.getCreationTime(), tb = b.getCreationTime();
                return tb < ta ? -1 : (ta < tb ? 1 : 0);
            }
        } cmp;
        t.sort(cmp);
        return t;
    }

    static bool isAudioFile(const juce::File& f)
    {
        const auto e = f.getFileExtension().toLowerCase();
        return e == ".wav" || e == ".aif" || e == ".aiff" || e == ".flac";
    }

    static juce::Array<juce::File> audioFilesIn(const juce::File& dir)
    {
        juce::Array<juce::File> files;
        for (auto& f : dir.findChildFiles(juce::File::findFiles, false))
            if (isAudioFile(f) && ! f.getFileName().startsWith("."))
                files.add(f);
        struct ByName
        {
            static int compareElements(const juce::File& a, const juce::File& b)
            {
                return a.getFileName().compareNatural(b.getFileName());
            }
        } cmp;
        files.sort(cmp);
        return files;
    }

    // "In 07 - Kick.wav" -> 6 (zero based); -1 when the name has no input number.
    static int inputNumberOf(const juce::File& f)
    {
        const auto n = f.getFileNameWithoutExtension();
        if (! n.startsWithIgnoreCase("In "))
            return -1;
        auto digits = n.substring(3).trimStart().initialSectionContainingOnly("0123456789");
        return digits.isEmpty() ? -1 : juce::jlimit(1, kMaxChannels, digits.getIntValue()) - 1;
    }

    static TakeInfo describe(const juce::File& dir)
    {
        TakeInfo t;
        t.dir = dir;
        t.name = dir.getFileName();
        juce::AudioFormatManager fm;
        fm.registerBasicFormats();

        int next = 0;
        for (auto& f : audioFilesIn(dir))
        {
            std::unique_ptr<juce::AudioFormatReader> r(fm.createReaderFor(f));
            if (r == nullptr)
                continue;
            ++t.numFiles;
            const int explicitCh = inputNumberOf(f);
            const int start = explicitCh >= 0 ? explicitCh : next;
            next = juce::jmax(next, start + (int) r->numChannels);
            t.numChannels = juce::jmax(t.numChannels, juce::jmin(kMaxChannels, start + (int) r->numChannels));
            t.rate = r->sampleRate;
            t.seconds = juce::jmax(t.seconds, (double) r->lengthInSamples / juce::jmax(1.0, r->sampleRate));
        }
        t.ok = t.numFiles > 0;
        return t;
    }

    //==========================================================================
    // Message thread: recording
    bool startRecording(double sampleRate, int numChannels, juce::String& error)
    {
        if (isRecording())
            return true;
        if (isPlaying())
        {
            error = "Stop playback before recording.";
            return false;
        }
        numChannels = juce::jlimit(0, kMaxChannels, numChannels);
        if (numChannels <= 0 || sampleRate <= 0.0)
        {
            error = "There are no audio inputs to record. Check Audio settings.";
            return false;
        }

        const auto name = "Take " + juce::Time::getCurrentTime().formatted("%Y-%m-%d %H-%M-%S");
        auto dir = folder().getChildFile(name);
        if (! dir.createDirectory())
        {
            error = "Could not create the take folder.";
            return false;
        }

        if (! writerThread.isThreadRunning())
            writerThread.startThread(juce::Thread::Priority::normal);

        juce::WavAudioFormat wav;
        std::vector<std::unique_ptr<juce::AudioFormatWriter::ThreadedWriter>> w;
        for (int ch = 0; ch < numChannels; ++ch)
        {
            auto f = dir.getChildFile("In " + juce::String(ch + 1).paddedLeft('0', 2) + ".wav");
            auto* stream = new juce::FileOutputStream(f);
            if (stream->failedToOpen())
            {
                delete stream;
                error = "Could not write to " + f.getFullPathName();
                w.clear();
                dir.deleteRecursively();
                return false;
            }
            std::unique_ptr<juce::AudioFormatWriter> fw(wav.createWriterFor(stream, sampleRate, 1u, 24, {}, 0));
            if (fw == nullptr)
            {
                error = "Could not create the recording files.";
                w.clear();
                dir.deleteRecursively();
                return false;
            }
            w.push_back(std::make_unique<juce::AudioFormatWriter::ThreadedWriter>(fw.release(), writerThread,
                                                                                  1 << 16));
        }

        for (auto& p : recPeak) p.store(0.0f);
        recordedFrames = 0;
        overruns = 0;
        recRate = sampleRate;
        recDir = dir;
        recChannels = numChannels;
        {
            const juce::SpinLock::ScopedLockType sl(recLock);
            writers = std::move(w);
        }
        recording = true;
        return true;
    }

    // Returns the take folder, or an empty File when nothing was recorded.
    juce::File stopRecording()
    {
        if (! recording.exchange(false))
            return {};

        std::vector<std::unique_ptr<juce::AudioFormatWriter::ThreadedWriter>> w;
        {
            const juce::SpinLock::ScopedLockType sl(recLock);
            w = std::move(writers);
            writers.clear();
        }
        w.clear();                                   // flushes and closes every file

        // Inputs that never carried a signal are not worth keeping (the file names say which input is which).
        int kept = 0;
        for (int ch = 0; ch < recChannels; ++ch)
        {
            const auto f = recDir.getChildFile("In " + juce::String(ch + 1).paddedLeft('0', 2) + ".wav");
            if (recPeak[(size_t) ch].load() < 0.0003f)       // below about -70 dB
                f.deleteFile();
            else
                ++kept;
        }
        if (kept == 0)
        {
            recDir.deleteRecursively();
            return {};
        }
        return recDir;
    }

    bool isRecording() const { return recording.load(); }
    double getRecordedSeconds() const { return recRate > 0.0 ? (double) recordedFrames.load() / recRate : 0.0; }
    int getRecordingChannels() const { return recChannels; }
    int getOverruns() const { return overruns.load(); }
    float getRecordPeak(int ch) const { return ch >= 0 && ch < kMaxChannels ? recPeak[(size_t) ch].load() : 0.0f; }

    //==========================================================================
    // Message thread: playback
    bool load(const juce::File& dir, juce::String& error)
    {
        stop();
        if (isRecording())
        {
            error = "Stop recording first.";
            return false;
        }

        if (! readerThread.isThreadRunning())
            readerThread.startThread(juce::Thread::Priority::normal);

        juce::AudioFormatManager fm;
        fm.registerBasicFormats();

        auto t = std::make_unique<Take>();
        int next = 0;
        for (auto& f : audioFilesIn(dir))
        {
            std::unique_ptr<juce::AudioFormatReader> r(fm.createReaderFor(f));
            if (r == nullptr)
                continue;

            if (t->rate == 0.0)
                t->rate = r->sampleRate;
            else if (std::abs(r->sampleRate - t->rate) > 1.0)
            {
                error = f.getFileName() + " has a different sample rate from the other files.";
                return false;
            }

            const int explicitCh = inputNumberOf(f);
            const int start = explicitCh >= 0 ? explicitCh : next;
            const int nch = (int) r->numChannels;
            next = juce::jmax(next, start + nch);
            if (start >= kMaxChannels)
                continue;

            auto tr = std::make_unique<Track>();
            tr->firstChannel = start;
            tr->numChannels = juce::jmin(nch, kMaxChannels - start);
            tr->sourceChannels = nch;
            t->length = juce::jmax(t->length, r->lengthInSamples);
            tr->reader = std::make_unique<juce::BufferingAudioReader>(r.release(), readerThread, 1 << 17);
            tr->reader->setReadTimeout(readTimeout);
            tr->interp.resize((size_t) tr->numChannels);
            t->channels = juce::jmax(t->channels, tr->firstChannel + tr->numChannels);
            t->tracks.push_back(std::move(tr));
        }

        if (t->tracks.empty() || t->length <= 0)
        {
            error = "No audio files were found in that take.";
            return false;
        }

        t->name = dir.getFileName();
        loadedPairs = (t->channels + 1) / 2;
        {
            const juce::SpinLock::ScopedLockType sl(takeLock);
            take = std::move(t);
        }
        position = 0;
        loaded = true;
        return true;
    }

    void unload()
    {
        stop();
        std::unique_ptr<Take> old;
        {
            const juce::SpinLock::ScopedLockType sl(takeLock);
            old = std::move(take);
        }
        loaded = false;
        loadedPairs = 0;
    }

    bool isLoaded() const { return loaded.load(); }
    int getLoadedPairs() const { return loadedPairs.load(); }

    juce::String getLoadedName() const
    {
        const juce::SpinLock::ScopedLockType sl(takeLock);
        return take != nullptr ? take->name : juce::String();
    }

    double getLengthSeconds() const
    {
        const juce::SpinLock::ScopedLockType sl(takeLock);
        return take != nullptr && take->rate > 0.0 ? (double) take->length / take->rate : 0.0;
    }

    double getPositionSeconds() const
    {
        const juce::SpinLock::ScopedLockType sl(takeLock);
        return take != nullptr && take->rate > 0.0 ? (double) position.load() / take->rate : 0.0;
    }

    void seekSeconds(double s)
    {
        const juce::SpinLock::ScopedLockType sl(takeLock);
        if (take == nullptr)
            return;
        position = juce::jlimit<juce::int64>(0, take->length, (juce::int64) (s * take->rate));
        for (auto& tr : take->tracks)
            for (auto& i : tr->interp)
                i.reset();
    }

    void play()
    {
        if (! loaded || isRecording())
            return;

        if (position.load() >= lengthFrames())
            position = 0;

        // Let the read-ahead buffers fill before the first block, so playback starts cleanly.
        {
            const juce::SpinLock::ScopedLockType sl(takeLock);
            if (take != nullptr)
            {
                juce::AudioBuffer<float> tmp(2, 256);
                for (auto& tr : take->tracks)
                {
                    tr->reader->setReadTimeout(400);
                    tr->reader->read(tmp.getArrayOfWritePointers(), juce::jmin(2, tr->sourceChannels),
                                     position.load(), 256);
                    tr->reader->setReadTimeout(readTimeout);
                }
            }
        }
        playing = true;
    }

    void pause() { playing = false; }

    void stop()
    {
        playing = false;
        position = 0;
        seekSeconds(0.0);
    }

    // 0 (the default) never waits, as the audio thread must not; offline use may wait for the disk.
    void setReadTimeoutMs(int ms) { readTimeout = ms; }

    bool isPlaying() const { return playing.load(); }
    void setLoop(bool b) { looping = b; }
    bool isLooping() const { return looping.load(); }

    //==========================================================================
    // Audio thread (or the self-test, which stands in for it)
    void prepare(double /*sampleRate*/, int maxBlock)
    {
        const int cap = juce::jmax(maxBlock, 64) * 2;
        scratch.setSize(kMaxChannels, cap, false, false, true);
        zeros.setSize(1, cap);
        zeros.clear();
        tmp.setSize(kMaxChannels, cap * 4 + 16, false, false, true);   // room to read faster than real time
        scratchCap = cap;
    }

    // Returns the pointers the racks should treat as the hardware inputs.
    const float* const* process(const float* const* in, int numIn, int numSamples, double deviceRate, int& numOut)
    {
        numOut = numIn;

        if (recording.load(std::memory_order_relaxed))
            recordBlock(in, numIn, numSamples);

        if (! playing.load(std::memory_order_relaxed) || numSamples > scratchCap)
            return in;

        const juce::SpinLock::ScopedTryLockType tl(takeLock);
        if (! tl.isLocked() || take == nullptr)
        {
            outPtrs.fill(nullptr);
            numOut = 0;
            return outPtrs.data();                  // loading right now: silence
        }

        outPtrs.fill(nullptr);
        const double ratio = deviceRate > 0.0 ? take->rate / deviceRate : 1.0;
        const bool direct = std::abs(ratio - 1.0) < 1.0e-6;
        const juce::int64 pos = position.load();
        const int want = direct ? numSamples : (int) std::ceil(ratio * numSamples) + 4;
        int used = numSamples;

        if (want > tmp.getNumSamples())
        {
            numOut = 0;
            return outPtrs.data();
        }

        if (pos >= take->length)
        {
            playing = false;                        // ran off the end
            numOut = 0;
            return outPtrs.data();
        }

        bool first = true;
        for (auto& tr : take->tracks)
        {
            float* const* t = tmp.getArrayOfWritePointers();
            for (int c = 0; c < tr->numChannels; ++c)
                juce::FloatVectorOperations::clear(t[c], want);

            if (! tr->reader->read(t, tr->numChannels, pos, want))
                for (int c = 0; c < tr->numChannels; ++c)
                    juce::FloatVectorOperations::clear(t[c], want);       // not buffered in time

            for (int c = 0; c < tr->numChannels; ++c)
            {
                auto* dst = scratch.getWritePointer(tr->firstChannel + c);
                if (direct)
                    juce::FloatVectorOperations::copy(dst, t[c], numSamples);
                else
                {
                    const int u = tr->interp[(size_t) c].process(ratio, t[c], dst, numSamples);
                    if (first && c == 0)
                        used = u;
                }
                outPtrs[(size_t) (tr->firstChannel + c)] = dst;
            }
            first = false;
        }

        const juce::int64 next = pos + used;
        if (next >= take->length)
        {
            if (looping.load())
            {
                position = 0;
                for (auto& tr : take->tracks)
                    for (auto& i : tr->interp)
                        i.reset();
            }
            else
            {
                position = take->length;
                playing = false;
            }
        }
        else
            position = next;

        numOut = take->channels;
        return outPtrs.data();
    }

private:
    struct Track
    {
        std::unique_ptr<juce::BufferingAudioReader> reader;
        int firstChannel = 0, numChannels = 0, sourceChannels = 0;
        std::vector<juce::LagrangeInterpolator> interp;
    };

    struct Take
    {
        std::vector<std::unique_ptr<Track>> tracks;
        double rate = 0.0;
        juce::int64 length = 0;
        int channels = 0;
        juce::String name;
    };

    juce::int64 lengthFrames() const
    {
        const juce::SpinLock::ScopedLockType sl(takeLock);
        return take != nullptr ? take->length : 0;
    }

    void recordBlock(const float* const* in, int numIn, int numSamples)
    {
        const juce::SpinLock::ScopedTryLockType tl(recLock);
        if (! tl.isLocked() || writers.empty() || numSamples > scratchCap)
            return;

        for (int ch = 0; ch < (int) writers.size(); ++ch)
        {
            const float* src = (ch < numIn && in != nullptr && in[ch] != nullptr) ? in[ch] : zeros.getReadPointer(0);
            const float m = juce::FloatVectorOperations::findMaximum(src, numSamples);
            const float mn = -juce::FloatVectorOperations::findMinimum(src, numSamples);
            auto& pk = recPeak[(size_t) ch];
            const float v = juce::jmax(m, mn);
            if (v > pk.load(std::memory_order_relaxed))
                pk.store(v, std::memory_order_relaxed);

            if (! writers[(size_t) ch]->write(&src, numSamples))
                overruns.fetch_add(1);
        }
        recordedFrames.fetch_add(numSamples);
    }

    juce::TimeSliceThread writerThread, readerThread;

    // recording
    mutable juce::SpinLock recLock;
    std::vector<std::unique_ptr<juce::AudioFormatWriter::ThreadedWriter>> writers;
    std::array<std::atomic<float>, kMaxChannels> recPeak {};
    std::atomic<bool> recording { false };
    std::atomic<juce::int64> recordedFrames { 0 };
    std::atomic<int> overruns { 0 };
    double recRate = 0.0;
    int recChannels = 0;
    juce::File recDir;

    // playback
    mutable juce::SpinLock takeLock;
    std::unique_ptr<Take> take;
    std::atomic<bool> playing { false }, looping { false }, loaded { false };
    std::atomic<juce::int64> position { 0 };
    std::atomic<int> loadedPairs { 0 };

    juce::AudioBuffer<float> scratch, zeros, tmp;
    int scratchCap = 0;
    int readTimeout = 0;
    std::array<const float*, kMaxChannels> outPtrs {};
};

#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "RackEngine.h"
#include "Theme.h"

//==============================================================================
// The "Soundcheck" page: record the inputs during a rehearsal, and play any take (or any multitrack
// recording you import) back in place of the live inputs, so a show can be built and tested
// without the console connected.
class SoundcheckPanel : public juce::Component, private juce::ListBoxModel, private juce::Timer
{
public:
    explicit SoundcheckPanel(RackEngine& e) : engine(e), sc(e.getSoundcheck())
    {
        list.setModel(this);
        list.setRowHeight(54);
        addAndMakeVisible(list);

        for (auto* b : { &recBtn, &playBtn, &stopBtn, &loopBtn, &loadBtn, &liveBtn, &importBtn, &folderBtnImp,
                         &renameBtn, &deleteBtn, &revealBtn })
            addAndMakeVisible(b);
        addAndMakeVisible(posSlider);
        addAndMakeVisible(timeLabel);

        recBtn.setButtonText("Record");
        playBtn.setButtonText("Play");
        stopBtn.setButtonText("Stop");
        loopBtn.setButtonText("Loop");
        loadBtn.setButtonText("Load take");
        liveBtn.setButtonText("Back to live inputs");
        importBtn.setButtonText("Import files...");
        folderBtnImp.setButtonText("Import folder...");
        renameBtn.setButtonText("Rename...");
        deleteBtn.setButtonText("Delete...");
        revealBtn.setButtonText("Show folder");

        loopBtn.setClickingTogglesState(true);
        loopBtn.setColour(juce::TextButton::buttonOnColourId, Theme::accent());
        recBtn.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff7a2630));
        recBtn.setColour(juce::TextButton::textColourOffId, juce::Colours::white);
        loadBtn.setColour(juce::TextButton::buttonColourId, Theme::accent());
        loadBtn.setColour(juce::TextButton::textColourOffId, juce::Colours::white);

        recBtn.setTooltip("Record every audio input of the interface to a new take (inputs that stay silent are not kept)");
        loadBtn.setTooltip("Use the selected take as the inputs (or double-click it)");
        liveBtn.setTooltip("Stop using the take: the racks listen to the interface again");
        importBtn.setTooltip("Bring in any recording: each file feeds the next free inputs (name them \"In 05 - Snare.wav\" to choose)");
        folderBtnImp.setTooltip("Import every audio file in a folder as one take, in name order");

        posSlider.setSliderStyle(juce::Slider::LinearHorizontal);
        posSlider.setTextBoxStyle(juce::Slider::NoTextBox, true, 0, 0);
        posSlider.setRange(0.0, 1.0, 0.0);
        posSlider.onValueChange = [this]
        {
            if (! updating && sc.isLoaded())
                sc.seekSeconds(posSlider.getValue() * sc.getLengthSeconds());
        };

        timeLabel.setJustificationType(juce::Justification::centredRight);
        timeLabel.setFont(juce::FontOptions(14.0f, juce::Font::bold));
        timeLabel.setColour(juce::Label::textColourId, Theme::text());

        recBtn.onClick = [this] { toggleRecord(); };
        playBtn.onClick = [this]
        {
            if (sc.isPlaying()) sc.pause();
            else                sc.play();
            updateControls();
        };
        stopBtn.onClick = [this] { sc.stop(); updateControls(); };
        loopBtn.onClick = [this] { sc.setLoop(loopBtn.getToggleState()); };
        loadBtn.onClick = [this] { loadSelected(); };
        liveBtn.onClick = [this] { engine.unloadSoundcheck(); setStatus("Using the live inputs again."); updateControls(); repaint(); };
        importBtn.onClick = [this] { importFiles(); };
        folderBtnImp.onClick = [this] { importFolder(); };
        renameBtn.onClick = [this] { renameSelected(); };
        deleteBtn.onClick = [this] { deleteSelected(); };
        revealBtn.onClick = [] { Soundcheck::folder().revealToUser(); };

        refresh();
        startTimerHz(15);
    }

    ~SoundcheckPanel() override { stopTimer(); }

    void refresh()
    {
        const auto keep = selected();
        takes.clear();
        infos.clear();
        for (auto& d : Soundcheck::listTakes())
        {
            takes.add(d);
            infos.push_back(Soundcheck::describe(d));
        }
        list.updateContent();
        const int idx = keep != juce::File() ? takes.indexOf(keep) : -1;
        if (idx >= 0) list.selectRow(idx);
        list.repaint();
        updateControls();
    }

    void paint(juce::Graphics& g) override
    {
        g.fillAll(Theme::background());
        auto p = getLocalBounds().toFloat();
        g.setColour(Theme::panel());
        g.fillRoundedRectangle(p, 10.0f);
        g.setColour(Theme::outline());
        g.drawRoundedRectangle(p.reduced(0.5f), 10.0f, 1.0f);

        g.setColour(Theme::muted());
        g.setFont(juce::FontOptions(12.5f, juce::Font::bold));
        g.drawText("VIRTUAL SOUNDCHECK", 16, 8, getWidth() - 32, 20, juce::Justification::centredLeft);

        juce::String line;
        juce::Colour col = Theme::muted();
        if (sc.isRecording())
        {
            line = "Recording " + juce::String(sc.getRecordingChannels()) + " inputs  -  "
                   + time(sc.getRecordedSeconds());
            if (sc.getOverruns() > 0)
                line << "  -  " << sc.getOverruns() << " buffer overruns (disk too slow)";
            col = juce::Colour(0xffff6b6b);
        }
        else if (sc.isLoaded())
        {
            line = "Playing take \"" + sc.getLoadedName() + "\": its recordings replace inputs 1-"
                   + juce::String(sc.getLoadedPairs() * 2) + " of the interface";
            col = Theme::warning();
        }
        else
            line = "Live inputs. Record a rehearsal, or import a multitrack recording, to soundcheck without the band.";
        g.setColour(col);
        g.setFont(juce::FontOptions(13.0f));
        g.drawText(line, 16, 30, getWidth() - 32, 20, juce::Justification::centredLeft, true);

        if (status.isNotEmpty())
        {
            g.setColour(Theme::muted());
            g.setFont(juce::FontOptions(12.0f));
            g.drawText(status, 16, 50, getWidth() - 32, 18, juce::Justification::centredLeft, true);
        }

        if (takes.isEmpty())
        {
            g.setColour(Theme::muted());
            g.setFont(juce::FontOptions(15.0f));
            g.drawText("No takes yet. Press Record, or import a multitrack recording.",
                       list.getBounds(), juce::Justification::centred, true);
        }
    }

    void resized() override
    {
        auto r = getLocalBounds().withTrimmedTop(72).reduced(12, 6);
        auto side = r.removeFromRight(170);
        r.removeFromRight(12);

        auto transport = r.removeFromTop(78);
        auto row1 = transport.removeFromTop(36);
        recBtn.setBounds(row1.removeFromLeft(110));
        row1.removeFromLeft(8);
        playBtn.setBounds(row1.removeFromLeft(80));
        row1.removeFromLeft(6);
        stopBtn.setBounds(row1.removeFromLeft(70));
        row1.removeFromLeft(6);
        loopBtn.setBounds(row1.removeFromLeft(70));
        transport.removeFromTop(8);
        timeLabel.setBounds(transport.removeFromRight(130));
        posSlider.setBounds(transport);

        r.removeFromTop(8);
        list.setBounds(r);

        int y = side.getY();
        auto place = [&](juce::Button& b, int gapAfter)
        {
            b.setBounds(side.getX(), y, side.getWidth(), 34);
            y += 34 + gapAfter;
        };
        place(loadBtn, 6);
        place(liveBtn, 16);
        place(importBtn, 6);
        place(folderBtnImp, 16);
        place(renameBtn, 6);
        place(deleteBtn, 16);
        place(revealBtn, 0);
    }

private:
    static juce::String time(double s)
    {
        const int m = (int) (s / 60.0);
        const double sec = s - m * 60.0;
        return juce::String(m).paddedLeft('0', 2) + ":" + juce::String(sec, 1).paddedLeft('0', 4);
    }

    juce::File selected() const
    {
        const int row = list.getSelectedRow();
        return row >= 0 && row < takes.size() ? takes[row] : juce::File();
    }

    void setStatus(const juce::String& s) { status = s; repaint(); }

    void timerCallback() override
    {
        if (! isVisible())
            return;

        updating = true;
        const double len = sc.getLengthSeconds();
        const double pos = sc.getPositionSeconds();
        if (sc.isLoaded() && len > 0.0 && ! posSlider.isMouseButtonDown())
            posSlider.setValue(pos / len, juce::dontSendNotification);
        updating = false;

        if (sc.isRecording())
            timeLabel.setText(time(sc.getRecordedSeconds()), juce::dontSendNotification);
        else if (sc.isLoaded())
            timeLabel.setText(time(pos) + " / " + time(len), juce::dontSendNotification);
        else
            timeLabel.setText({}, juce::dontSendNotification);

        updateControls();
        repaint(0, 0, getWidth(), 72);
    }

    void updateControls()
    {
        const bool rec = sc.isRecording();
        const bool loadedTake = sc.isLoaded();
        const bool blink = rec && ((juce::Time::getMillisecondCounter() / 500) % 2 == 0);

        recBtn.setButtonText(rec ? "Stop rec" : "Record");
        recBtn.setColour(juce::TextButton::buttonColourId, rec ? (blink ? juce::Colour(0xffe5384a) : juce::Colour(0xff9c2b39))
                                                              : juce::Colour(0xff7a2630));
        recBtn.setEnabled(! sc.isPlaying() && engine.ownsAudioDevice());
        playBtn.setButtonText(sc.isPlaying() ? "Pause" : "Play");
        playBtn.setEnabled(loadedTake && ! rec);
        stopBtn.setEnabled(loadedTake && ! rec);
        posSlider.setEnabled(loadedTake && ! rec);
        liveBtn.setEnabled(loadedTake && ! rec);

        const bool has = selected() != juce::File();
        loadBtn.setEnabled(has && ! rec);
        renameBtn.setEnabled(has && ! rec);
        deleteBtn.setEnabled(has && ! rec);
        importBtn.setEnabled(! rec);
        folderBtnImp.setEnabled(! rec);
    }

    void toggleRecord()
    {
        if (sc.isRecording())
        {
            const auto dir = sc.stopRecording();
            if (dir == juce::File())
                setStatus("Nothing was recorded: every input was silent.");
            else
                setStatus("Saved \"" + dir.getFileName() + "\".");
            refresh();
            if (dir != juce::File())
                list.selectRow(takes.indexOf(dir));
        }
        else
        {
            juce::String err;
            if (! engine.startSoundcheckRecording(err))
                setStatus(err);
            else
                setStatus("Recording...");
        }
        updateControls();
        repaint();
    }

    void loadSelected()
    {
        const auto f = selected();
        if (f == juce::File())
            return;
        juce::String err;
        if (engine.loadSoundcheck(f, err))
            setStatus("Loaded \"" + f.getFileName() + "\". Press Play.");
        else
            setStatus(err);
        updateControls();
        repaint();
    }

    //--------------------------------------------------------------------------
    void importFiles()
    {
        chooser = std::make_unique<juce::FileChooser>("Choose the audio files to import (one per input, or multichannel)",
                                                      juce::File(), "*.wav;*.aif;*.aiff;*.flac");
        chooser->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles
                                 | juce::FileBrowserComponent::canSelectMultipleItems,
                             [this](const juce::FileChooser& fc)
                             {
                                 juce::Array<juce::File> files;
                                 for (auto& f : fc.getResults())
                                     files.add(f);
                                 startImport(files);
                             });
    }

    void importFolder()
    {
        chooser = std::make_unique<juce::FileChooser>("Choose a folder of audio files", juce::File());
        chooser->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
                             [this](const juce::FileChooser& fc)
                             {
                                 const auto d = fc.getResult();
                                 if (d.isDirectory())
                                     startImport(Soundcheck::audioFilesIn(d));
                             });
    }

    void startImport(juce::Array<juce::File> files)
    {
        juce::Array<juce::File> audio;
        for (auto& f : files)
            if (Soundcheck::isAudioFile(f))
                audio.add(f);
        if (audio.isEmpty())
        {
            setStatus("No audio files were chosen.");
            return;
        }

        struct ByName
        {
            static int compareElements(const juce::File& a, const juce::File& b)
            {
                return a.getFileName().compareNatural(b.getFileName());
            }
        } cmp;
        audio.sort(cmp);

        const auto dest = Soundcheck::folder().getNonexistentChildFile(
            "Import " + juce::Time::getCurrentTime().formatted("%Y-%m-%d %H-%M-%S"), {}, false);
        setStatus("Importing " + juce::String(audio.size()) + " file(s)...");

        juce::Component::SafePointer<SoundcheckPanel> safe(this);
        juce::Thread::launch([safe, audio, dest]
        {
            juce::AudioFormatManager fm;
            fm.registerBasicFormats();
            dest.createDirectory();

            int next = 0, copied = 0;
            for (auto& f : audio)
            {
                std::unique_ptr<juce::AudioFormatReader> r(fm.createReaderFor(f));
                if (r == nullptr)
                    continue;
                const int explicitCh = Soundcheck::inputNumberOf(f);
                const int start = explicitCh >= 0 ? explicitCh : next;
                next = juce::jmax(next, start + (int) r->numChannels);
                if (start >= Soundcheck::kMaxChannels)
                    continue;
                r.reset();

                auto stem = f.getFileNameWithoutExtension();
                if (explicitCh >= 0)
                {
                    // keep the user's own numbering, drop the "In NN" they typed before the label
                    auto after = stem.substring(3).trimStart().trimCharactersAtStart("0123456789").trimStart();
                    stem = after.trimCharactersAtStart("-_ ");
                }
                auto name = "In " + juce::String(start + 1).paddedLeft('0', 2)
                            + (stem.isNotEmpty() ? " - " + stem : juce::String()) + f.getFileExtension();
                if (f.copyFileTo(dest.getChildFile(name)))
                    ++copied;
            }

            juce::MessageManager::callAsync([safe, dest, copied]
            {
                if (safe == nullptr)
                    return;
                if (copied == 0)
                {
                    dest.deleteRecursively();
                    safe->setStatus("Could not read any of those files.");
                }
                else
                    safe->setStatus("Imported " + juce::String(copied) + " file(s) as \"" + dest.getFileName() + "\".");
                safe->refresh();
                const int idx = safe->takes.indexOf(dest);
                if (idx >= 0)
                    safe->list.selectRow(idx);
            });
        });
    }

    void renameSelected()
    {
        const auto f = selected();
        if (f == juce::File())
            return;

        auto* aw = new juce::AlertWindow("Rename take", "New name:", juce::MessageBoxIconType::NoIcon);
        aw->addTextEditor("name", f.getFileName());
        aw->addButton("Rename", 1, juce::KeyPress(juce::KeyPress::returnKey));
        aw->addButton("Cancel", 0, juce::KeyPress(juce::KeyPress::escapeKey));
        juce::Component::SafePointer<SoundcheckPanel> safe(this);
        aw->enterModalState(true, juce::ModalCallbackFunction::create([safe, f, aw](int r)
        {
            if (r != 1 || safe == nullptr)
                return;
            const auto n = juce::File::createLegalFileName(aw->getTextEditorContents("name").trim());
            if (n.isEmpty() || n == f.getFileName())
                return;
            if (safe->sc.isLoaded() && safe->sc.getLoadedName() == f.getFileName())
                safe->engine.unloadSoundcheck();
            if (! f.moveFileTo(f.getSiblingFile(n)))
                safe->setStatus("Could not rename that take.");
            safe->refresh();
        }), true);
    }

    void deleteSelected()
    {
        const auto f = selected();
        if (f == juce::File())
            return;

        juce::Component::SafePointer<SoundcheckPanel> safe(this);
        juce::AlertWindow::showAsync(juce::MessageBoxOptions()
                                         .withIconType(juce::MessageBoxIconType::WarningIcon)
                                         .withTitle("Delete take")
                                         .withMessage("Delete \"" + f.getFileName() + "\" and its recordings from the disk? This cannot be undone.")
                                         .withButton("Delete")
                                         .withButton("Cancel"),
                                     [safe, f](int r)
                                     {
                                         if (r != 1 || safe == nullptr)
                                             return;
                                         if (safe->sc.isLoaded() && safe->sc.getLoadedName() == f.getFileName())
                                             safe->engine.unloadSoundcheck();
                                         f.deleteRecursively();
                                         safe->refresh();
                                     });
    }

    //--------------------------------------------------------------------------
    int getNumRows() override { return takes.size(); }

    void paintListBoxItem(int row, juce::Graphics& g, int w, int h, bool isSelected) override
    {
        if (row >= takes.size() || row >= (int) infos.size())
            return;
        const auto& info = infos[(size_t) row];
        const bool isLoaded = sc.isLoaded() && sc.getLoadedName() == info.name;

        auto r = juce::Rectangle<float>(2.0f, 2.0f, (float) w - 4.0f, (float) h - 4.0f);
        g.setColour(isSelected ? Theme::row().brighter(0.1f) : Theme::row());
        g.fillRoundedRectangle(r, 8.0f);
        if (isSelected)
        {
            g.setColour(Theme::accent());
            g.drawRoundedRectangle(r.reduced(0.5f), 8.0f, 1.5f);
        }

        g.setColour(isLoaded ? Theme::warning() : Theme::tint(info.name));
        g.fillRoundedRectangle(14.0f, (float) h * 0.5f - 12.0f, 5.0f, 24.0f, 2.5f);

        g.setColour(Theme::text());
        g.setFont(juce::FontOptions(16.0f, juce::Font::bold));
        g.drawText(info.name, 30, 6, w - 160, 24, juce::Justification::centredLeft, true);

        g.setColour(Theme::muted());
        g.setFont(juce::FontOptions(12.5f));
        g.drawText(info.ok ? juce::String(info.numChannels) + " inputs  -  " + time(info.seconds) + "  -  "
                                 + juce::String(info.rate / 1000.0, 1) + " kHz"
                           : "No readable audio files",
                   30, 30, w - 160, 18, juce::Justification::centredLeft, true);

        if (isLoaded)
        {
            g.setColour(Theme::warning());
            g.setFont(juce::FontOptions(12.5f, juce::Font::bold));
            g.drawText("IN USE", w - 100, 0, 88, h, juce::Justification::centredRight);
        }
    }

    void selectedRowsChanged(int) override { updateControls(); }

    void listBoxItemDoubleClicked(int row, const juce::MouseEvent&) override
    {
        list.selectRow(row);
        loadSelected();
    }

    RackEngine& engine;
    Soundcheck& sc;
    juce::ListBox list;
    juce::Array<juce::File> takes;
    std::vector<Soundcheck::TakeInfo> infos;
    juce::TextButton recBtn, playBtn, stopBtn, loopBtn, loadBtn, liveBtn, importBtn, folderBtnImp, renameBtn, deleteBtn, revealBtn;
    juce::Slider posSlider;
    juce::Label timeLabel;
    juce::String status;
    bool updating = false;
    std::unique_ptr<juce::FileChooser> chooser;
};

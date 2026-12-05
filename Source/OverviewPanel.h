#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "RackEngine.h"
#include "Theme.h"

// Needs LevelMeter and rackColour() from MainComponent.h, which includes this file.

//==============================================================================
// One rack as a vertical channel strip, like SuperRack's overview page: name, input selector,
// input meter, the plugin slots, output selector, output meter + fader, mute / solo.
class RackStrip : public juce::Component
{
public:
    static constexpr int kSlotH = 21;

    std::function<void(int)> onSelect;                 // rack
    std::function<void(int, int)> onOpenSlot;          // rack, slot
    std::function<void(int)> onAddPlugin;              // rack

    RackStrip(RackEngine& e, int rackIndex)
        : engine(e), row(rackIndex),
          inMeter([this](int ch) { return engine.takeRackInputPeak(row, ch); }, "IN", "Level at this rack's input."),
          outMeter([this](int ch) { return engine.takeRackPeak(row, ch); }, "OUT", "Level at this rack's output.")
    {
        for (auto* c : std::initializer_list<juce::Component*> { &inCombo, &outCombo, &inMeter, &outMeter, &fader,
                                                                  &activeBtn, &mute, &solo })
            addAndMakeVisible(c);

        inCombo.onChange = [this]
        {
            if (! updating) engine.setRackInputPair(row, inCombo.getSelectedId() - 2);
        };
        outCombo.onChange = [this]
        {
            if (! updating) engine.setRackOutputPair(row, outCombo.getSelectedId() - 2);
        };
        inCombo.setTooltip("Which stereo input feeds this rack");
        outCombo.setTooltip("Which stereo output this rack plays to");

        fader.setSliderStyle(juce::Slider::LinearVertical);
        fader.setRange(-60.0, 12.0, 0.1);
        fader.setDoubleClickReturnValue(true, 0.0);
        fader.setTextValueSuffix(" dB");
        fader.setTextBoxStyle(juce::Slider::TextBoxBelow, false, 60, 18);
        fader.setTooltip("Rack fader (double-click for 0 dB)");
        fader.onValueChange = [this]
        {
            if (! updating)
                engine.setRackGain(row, juce::Decibels::decibelsToGain((float) fader.getValue(), -60.0f));
        };

        activeBtn.setButtonText("IN");
        activeBtn.setTooltip("Plugins in: lit while every plugin of this rack is on. Click to bypass or enable them all.");
        activeBtn.setColour(juce::TextButton::buttonOnColourId, juce::Colour(0xff2fae5f));
        activeBtn.setColour(juce::TextButton::textColourOnId, juce::Colours::black);
        activeBtn.setClickingTogglesState(false);
        activeBtn.onClick = [this] { engine.setRackPluginsBypassed(row, engine.isRackActive(row)); };

        mute.setButtonText("MUTE");
        solo.setButtonText("SOLO");
        mute.setClickingTogglesState(true);
        solo.setClickingTogglesState(true);
        mute.setColour(juce::TextButton::buttonOnColourId, Theme::warning());
        solo.setColour(juce::TextButton::buttonOnColourId, juce::Colour(0xff3ddc84));
        mute.setColour(juce::TextButton::textColourOnId, juce::Colours::black);
        solo.setColour(juce::TextButton::textColourOnId, juce::Colours::black);
        mute.onClick = [this] { engine.setRackMute(row, mute.getToggleState()); };
        solo.onClick = [this] { engine.setRackSolo(row, solo.getToggleState()); };

        update();
    }

    int getRack() const { return row; }

    // Brings the strip up to date with the engine (called whenever the racks change).
    void update()
    {
        updating = true;
        name = engine.getRackName(row);
        colour = rackColour(engine, row, name);

        juce::String group;
        const auto gid = engine.getRackGroup(row);
        for (int i = 0; i < engine.getNumGroups(); ++i)
            if (engine.getGroupId(i) == gid)
                group = engine.getGroupName(i);
        groupName = group;

        fillCombo(inCombo, engine.getNumInputPairs(), engine.getRackInputPair(row));
        fillCombo(outCombo, engine.getNumOutputPairs(), engine.getRackOutputPair(row));

        fader.setValue(juce::Decibels::gainToDecibels(engine.getRackGain(row), -60.0f), juce::dontSendNotification);
        mute.setToggleState(engine.isRackMuted(row), juce::dontSendNotification);
        solo.setToggleState(engine.isRackSoloed(row), juce::dontSendNotification);
        activeBtn.setToggleState(engine.isRackActive(row), juce::dontSendNotification);
        activeBtn.setEnabled(engine.getRackNumSlots(row) > 0);
        latency = engine.getRackLatency(row);
        selected = engine.getSelectedRack() == row;
        updating = false;
        repaint();
    }

    void paint(juce::Graphics& g) override
    {
        auto b = getLocalBounds().toFloat().reduced(1.5f);
        g.setColour(Theme::panel());
        g.fillRoundedRectangle(b, 6.0f);
        g.setColour(selected ? juce::Colours::white.withAlpha(0.85f) : Theme::outline());
        g.drawRoundedRectangle(b, 6.0f, selected ? 1.8f : 1.0f);

        // header
        g.setColour(colour);
        g.fillRoundedRectangle(b.getX() + 6.0f, b.getY() + 4.0f, b.getWidth() - 12.0f, 3.0f, 1.5f);
        g.setColour(Theme::text());
        g.setFont(juce::FontOptions(14.0f, juce::Font::bold));
        g.drawText(name, headerArea.withTrimmedBottom(12), juce::Justification::centred, true);
        g.setColour(groupName.isNotEmpty() ? Theme::warning() : Theme::muted().withAlpha(0.6f));
        g.setFont(juce::FontOptions(10.0f));
        g.drawText(groupName.isNotEmpty() ? groupName : juce::String(row + 1),
                   headerArea.withTop(headerArea.getBottom() - 13), juce::Justification::centred, true);

        g.setColour(Theme::muted());
        g.setFont(juce::FontOptions(9.5f, juce::Font::bold));
        g.drawText("INPUT", inLabel, juce::Justification::centred);
        g.drawText("OUTPUT", outLabel, juce::Justification::centred);
        g.setFont(juce::FontOptions(9.5f));
        g.drawText(latency > 0 ? "LTNC " + juce::String(latency) : juce::String("LTNC 0"), latencyArea,
                   juce::Justification::centred);

        // plugin slots
        const int n = engine.getRackNumSlots(row);
        const int rows = juce::jmax(1, slotArea.getHeight() / kSlotH);
        for (int i = 0; i < rows; ++i)
        {
            auto r = juce::Rectangle<float>((float) slotArea.getX(), (float) (slotArea.getY() + i * kSlotH),
                                            (float) slotArea.getWidth(), (float) kSlotH - 2.0f);
            if (i < n && (i < rows - 1 || n == rows))
            {
                const bool byp = engine.isRackSlotBypassed(row, i);
                g.setColour(byp ? juce::Colour(0xff2b303c) : juce::Colour(0xff3b8fd9));
                g.fillRoundedRectangle(r, 2.0f);
                g.setColour(byp ? Theme::muted() : juce::Colours::white);
                g.setFont(juce::FontOptions(11.0f, juce::Font::bold));
                g.drawText(engine.getRackSlotName(row, i), r.reduced(4.0f, 0.0f), juce::Justification::centredLeft, true);
            }
            else if (i < n)
            {
                g.setColour(Theme::muted());
                g.setFont(juce::FontOptions(11.0f));
                g.drawText("+" + juce::String(n - i) + " more", r, juce::Justification::centred);
            }
            else
            {
                g.setColour(juce::Colour(0xff20242d));
                g.fillRoundedRectangle(r, 2.0f);
                g.setColour(Theme::muted().withAlpha(0.45f));
                g.setFont(juce::FontOptions(13.0f));
                g.drawText("+", r, juce::Justification::centred);
            }
        }
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced(5, 7);
        headerArea = r.removeFromTop(34);
        r.removeFromTop(2);

        inLabel = r.removeFromTop(11);
        inCombo.setBounds(r.removeFromTop(22));
        latencyArea = r.removeFromTop(14);

        const int bottomFixed = 11 + 22 + 6 + 26 + 4;     // output label, combo, gaps, mute/solo row
        const int rest = r.getHeight() - bottomFixed - 24;     // minus the IN button
        const int meterH = juce::jlimit(46, 96, rest / 5);
        const int mixH = juce::jlimit(90, 170, rest * 38 / 100);

        inMeter.setBounds(r.removeFromTop(meterH).reduced(r.getWidth() / 4, 0));
        r.removeFromTop(3);
        activeBtn.setBounds(r.removeFromTop(21));
        r.removeFromTop(4);

        auto bottom = r.removeFromBottom(bottomFixed + mixH);
        slotArea = r.withTrimmedBottom(3);

        outLabel = bottom.removeFromTop(11);
        outCombo.setBounds(bottom.removeFromTop(22));
        bottom.removeFromTop(3);
        auto mix = bottom.removeFromTop(mixH);
        outMeter.setBounds(mix.removeFromLeft(mix.getWidth() * 38 / 100));
        fader.setBounds(mix);
        bottom.removeFromTop(3);
        auto btns = bottom.removeFromTop(24);
        mute.setBounds(btns.removeFromLeft(btns.getWidth() * 55 / 100).reduced(1, 0));
        solo.setBounds(btns.reduced(1, 0));
    }

    void mouseDown(const juce::MouseEvent& e) override
    {
        if (onSelect)
            onSelect(row);

        if (! slotArea.contains(e.getPosition()))
            return;

        const int n = engine.getRackNumSlots(row);
        const int rows = juce::jmax(1, slotArea.getHeight() / kSlotH);
        const int i = (e.y - slotArea.getY()) / kSlotH;
        if (i < 0 || i >= rows)
            return;

        if (i < n && (i < rows - 1 || n == rows))
        {
            if (e.mods.isPopupMenu())
                showSlotMenu(i);
            else if (onOpenSlot)
                onOpenSlot(row, i);
        }
        else if (i >= n && ! e.mods.isPopupMenu() && onAddPlugin)
            onAddPlugin(row);
    }

    void mouseDoubleClick(const juce::MouseEvent& e) override
    {
        if (! headerArea.contains(e.getPosition()))
            return;

        auto* aw = new juce::AlertWindow("Rename rack", "New name:", juce::MessageBoxIconType::NoIcon);
        aw->addTextEditor("name", name);
        aw->addButton("Rename", 1, juce::KeyPress(juce::KeyPress::returnKey));
        aw->addButton("Cancel", 0, juce::KeyPress(juce::KeyPress::escapeKey));
        juce::Component::SafePointer<RackStrip> safe(this);
        aw->enterModalState(true, juce::ModalCallbackFunction::create([safe, aw](int r)
        {
            if (r == 1 && safe != nullptr)
            {
                const auto n = aw->getTextEditorContents("name").trim();
                if (n.isNotEmpty())
                    safe->engine.renameRack(safe->row, n);
            }
        }), true);
    }

private:
    void fillCombo(juce::ComboBox& box, int pairs, int current)
    {
        const auto sig = juce::String(pairs) + "/" + juce::String(current);
        if (box.getName() != sig)
        {
            box.setName(sig);
            box.clear(juce::dontSendNotification);
            box.addItem("-", 1);
            const int count = juce::jmax(pairs, current + 1);
            for (int p = 0; p < count; ++p)
                box.addItem(juce::String(p * 2 + 1) + "-" + juce::String(p * 2 + 2), p + 2);
        }
        box.setSelectedId(current + 2, juce::dontSendNotification);
    }

    void showSlotMenu(int slot)
    {
        const bool byp = engine.isRackSlotBypassed(row, slot);
        const int n = engine.getRackNumSlots(row);
        juce::PopupMenu m;
        m.addItem(1, "Open");
        m.addItem(2, byp ? "Enable" : "Bypass");
        m.addSeparator();
        m.addItem(3, "Move up", slot > 0);
        m.addItem(4, "Move down", slot < n - 1);
        m.addSeparator();
        m.addItem(5, "Remove");

        juce::Component::SafePointer<RackStrip> safe(this);
        m.showMenuAsync(juce::PopupMenu::Options(), [safe, slot, byp](int r)
        {
            if (safe == nullptr || r == 0)
                return;
            auto& e = safe->engine;
            e.selectRack(safe->row);            // the chain calls below act on the selected rack
            if (r == 1 && safe->onOpenSlot) safe->onOpenSlot(safe->row, slot);
            if (r == 2) e.setBypassed(slot, ! byp);
            if (r == 3) e.moveSlot(slot, -1);
            if (r == 4) e.moveSlot(slot, 1);
            if (r == 5) e.removeSlot(slot);
        });
    }

    RackEngine& engine;
    int row = 0;
    juce::String name, groupName;
    juce::Colour colour;
    int latency = 0;
    bool selected = false, updating = false;

    juce::ComboBox inCombo, outCombo;
    LevelMeter inMeter, outMeter;
    juce::Slider fader;
    juce::TextButton activeBtn, mute, solo;
    juce::Rectangle<int> headerArea, inLabel, outLabel, latencyArea, slotArea;
};

//==============================================================================
// The "Overview" page: every rack of the chosen layer side by side, plus layer buttons.
class OverviewPanel : public juce::Component
{
public:
    std::function<void(int, int)> onOpenSlot;
    std::function<void(int)> onAddPlugin;

    explicit OverviewPanel(RackEngine& e) : engine(e)
    {
        addRackBtn.setButtonText("+ Rack");
        addRackBtn.onClick = [this] { engine.addRack(); };
        addAndMakeVisible(addRackBtn);
        viewport.setScrollBarsShown(false, true);
        viewport.setViewedComponent(&holder, false);
        addAndMakeVisible(viewport);

        for (int i = 0; i < kLayers + 1; ++i)
        {
            auto& b = layerBtns[(size_t) i];
            b.setButtonText(i < kLayers ? juce::String(i * 16 + 1) + "-" + juce::String(i * 16 + 16) : juce::String("All"));
            b.setClickingTogglesState(false);
            b.setColour(juce::TextButton::buttonOnColourId, Theme::accent());
            b.onClick = [this, i] { layer = i < kLayers ? i : -1; sync(); };
            addAndMakeVisible(b);
        }
    }

    // Rebuilds the strips when the set of racks changed, otherwise just refreshes them.
    void sync()
    {
        const int total = engine.getNumRacks();
        if (layer >= 0 && layer * 16 >= total)
            layer = juce::jmax(0, (total - 1) / 16);

        std::vector<int> wanted;
        for (int i = 0; i < total; ++i)
            if (layer < 0 || i / 16 == layer)
                wanted.push_back(i);

        bool same = wanted.size() == strips.size();
        for (size_t i = 0; same && i < wanted.size(); ++i)
            same = strips[i]->getRack() == wanted[i];

        if (! same)
        {
            strips.clear();
            for (int i : wanted)
            {
                auto s = std::make_unique<RackStrip>(engine, i);
                s->onSelect = [this](int r) { engine.selectRack(r); };
                s->onOpenSlot = [this](int r, int sl) { if (onOpenSlot) onOpenSlot(r, sl); };
                s->onAddPlugin = [this](int r) { if (onAddPlugin) onAddPlugin(r); };
                holder.addAndMakeVisible(*s);
                strips.push_back(std::move(s));
            }
            layoutStrips();
        }
        else
            for (auto& s : strips)
                s->update();

        for (int i = 0; i < kLayers + 1; ++i)
        {
            auto& b = layerBtns[(size_t) i];
            b.setVisible(i == kLayers ? total > 16 : i * 16 < total);
            b.setToggleState(i < kLayers ? layer == i : layer < 0, juce::dontSendNotification);
        }
        resized();
        repaint();
    }

    void paint(juce::Graphics& g) override
    {
        g.fillAll(Theme::background());
        auto p = getLocalBounds().toFloat();
        g.setColour(Theme::panel().darker(0.2f));
        g.fillRoundedRectangle(p, 10.0f);
        g.setColour(Theme::outline());
        g.drawRoundedRectangle(p.reduced(0.5f), 10.0f, 1.0f);
        g.setColour(Theme::muted());
        g.setFont(juce::FontOptions(10.5f, juce::Font::bold));
        g.drawText("LAYERS", sideTitle, juce::Justification::centredLeft);
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced(10, 8);
        auto side = r.removeFromLeft(78);
        r.removeFromLeft(8);
        sideTitle = side.removeFromTop(16);
        for (auto& b : layerBtns)
            if (b.isVisible())
            {
                b.setBounds(side.removeFromTop(30).reduced(0, 2));
            }
        addRackBtn.setBounds(side.removeFromBottom(30).reduced(0, 2));

        viewport.setBounds(r);
        layoutStrips();
    }

private:
    static constexpr int kLayers = 4;

    void layoutStrips()
    {
        const int n = (int) strips.size();
        if (n == 0)
        {
            holder.setSize(viewport.getMaximumVisibleWidth(), viewport.getMaximumVisibleHeight());
            return;
        }

        const int vw = viewport.getMaximumVisibleWidth();
        const int vh = viewport.getMaximumVisibleHeight();
        const int w = juce::jlimit(92, 130, vw / juce::jmax(1, n));
        holder.setSize(juce::jmax(vw, w * n), vh);
        for (int i = 0; i < n; ++i)
            strips[(size_t) i]->setBounds(i * w, 0, w - 4, vh);
    }

    RackEngine& engine;
    int layer = 0;
    juce::Viewport viewport;
    juce::Component holder;
    std::vector<std::unique_ptr<RackStrip>> strips;
    std::array<juce::TextButton, kLayers + 1> layerBtns;
    juce::TextButton addRackBtn;
    juce::Rectangle<int> sideTitle;
};

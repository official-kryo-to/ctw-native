// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// HUDText's on-screen strings: the Gfx2d sprites they are made of (cGlobalSpriteManager's render lists,
// cSprite::CalculateVerts and RefreshSprite, AddSpriteImpl's text path), cHudString, the text-and-box elements
// cTextWithBox (g_ObjectiveText's cObjectiveText and g_HelpText's cHelpText_DynamicHudElement) and g_DynamicHud
// (cDynamicHudLayout), which lays them out in the 1024 x 768 HUD space every frame.
#pragma once
#include "gfx/gametext.h"
#include "script/brief.h"
#include <cstdint>
#include <functional>
#include <list>
#include <memory>
#include <string>
#include <vector>

struct SpriteDef;

namespace HudText {

// Gfx2d::cPrintingText: a text typed into its sprite a few characters at a time (0xFEF0..0xFEF7 set the speed,
// 0xFEF8 + n pauses), each line started where its justification puts it
struct PrintingText {
    std::u16string text;                   // +0x10
    uint16_t pos = 0, lineEnd = 0;         // +0, +2
    unsigned justification = 0;            // +4: the sprite's, put back when it is done
    uint8_t lineY = 0xFF, delay = 0, speed = 0;   // +8, +9, +0xA
    bool update(GameText::TextSprite& s);  // cPrintingText::Update: true once it is all typed
};

// Gfx2d::cSprite: a cTextSprite, or an image from a sprite sheet
struct Sprite {
    std::shared_ptr<GameText::TextSprite> text;
    const SpriteDef* image = nullptr;      // +0x88 (cSpriteData)
    int16_t x = 0, y = 0;                  // +0x28, +0x2A: the HUD space, y down
    bool visible = true;                   // +0x18 (ShowSprite)
    uint8_t priority = 0;                  // +0x1E: its render list (lists 6 down to 0 are drawn)
    uint8_t style = 0x10;                  // +0x1F: 0xE draws the black shadow, 0x11 an outline
    unsigned ortho = 0;                    // +0x9C: cPdaApp::OrthoCorrectionBeforeRender's mode
    float alpha = 1.f;                     // +0x64
    uint16_t scaleX = 0x100, scaleY = 0x100;   // +0x30, +0x32 (8.8)
    int16_t uvAdd[4] = {0, 0, 0, 0};       // +0x50 u0, +0x54 v0, +0x58 u1, +0x5C v1 (the sheet's 2048ths)
    std::shared_ptr<Sprite> shadow;        // +0x10, moved, shown and re-listed with it
    std::unique_ptr<PrintingText> printing;   // +0x90 while +0x21 is 3
    void setPos(int px, int py);           // SetSpritePos
    void show(bool on);                    // ShowSprite
    void setScale(int32_t sx, int32_t sy); // SetSpriteScale (cFixed 20.12)
    void setImage(const SpriteDef* d);     // SetSpriteData
    int width() const;                     // GetSpriteWidth
    int height() const;                    // +0x24
};

// the sheet cTaskBar::GetSpriteDataAllwaysLoaded draws from (SS_AlwaysLoaded): its definitions and texture
void SetAlwaysLoaded(const std::vector<SpriteDef>* defs, unsigned texture, int pngWidth, int pngHeight);
const SpriteDef* AlwaysLoaded(int index);
// that sheet's texture (0 before SetAlwaysLoaded) and RefreshSprite's texel shifts on it (11 - its log2 size)
unsigned AlwaysLoadedTexture(int* shiftU, int* shiftV);

// cGlobalSpriteManager::AddSpriteImpl(text, font, x, y, restriction, style, width, justification, first, max, ..):
// nothing when the text has no height
std::shared_ptr<Sprite> AddText(const std::u16string& text, int font, int x, int y, unsigned style, unsigned width,
                                int justification, uint16_t firstLine, uint16_t maxLines);
std::shared_ptr<Sprite> AddImage(const SpriteDef* image);   // AddSpriteImpl(data, .., 0, 0, 0, 0, style 0x10)
void SetPriority(const std::shared_ptr<Sprite>& s, unsigned priority);
// RefreshSprite's cPrintingText::Update for the typing sprites (once a frame), and its Skip once one is typed or the
// player asks (cSprite::SkipTextPrinting): the whole text again at its justification. scale: the text scale they type
// at (cutSceneScale in a cutscene, else 1.5)
void UpdatePrinting(float scale);
void SkipPrinting(const std::shared_ptr<Sprite>& s, float scale);   // SetPriority(p, true): re-listed as newest
void RemoveSprite(const std::shared_ptr<Sprite>& s);   // RemoveSprite(s, true): it and its shadow
void RenderSprites(int width, int height);           // cPda::Render's ProcessSprites over the lists
// cGlInterface::SetAspectCorrectOrthoMatrix(0, 1024, 0, 768, 0, 1), y up
void AspectCorrectOrtho(int width, int height);
// a screen point (drawable pixels) in the HUD's aspect-corrected 1024 x 768 space (cTouchScreen's coordinates)
void ScreenToHud(int sx, int sy, int width, int height, int out[2]);
// The zone-text mode's projection at zero app offset; the renderer caches it on first use.
void ZoneTextProjection(int width, int height, float out[16]);

// cHudString<uint> and cHudString<HELP_TEXT_PARAMS>
struct HudString {
    std::u16string text;
    int font = 2;
    unsigned frames = 0, total = 0;        // +0xC counts down to 1 (0 stays), +0x10
    int hjust = 0, vjust = 0;              // +0x14, +0x18 (eDynamicHudJustify)
    int height = 0;                        // +0x1C: TextSize's at the phone text scale 1.5
    bool keep = false;                     // MarkForNotClear (+0x24, the help's +0x50)
    bool flag = false;                     // +0x25 / +0x51: SetAlphaModifiable(!flag)
    // HELP_TEXT_PARAMS: the icon (an SS_AlwaysLoaded sprite), whether it sits left of the text, the callback a touch
    // on the box invokes
    unsigned icon = 0x4E;
    bool iconLeft = false;
    std::function<void()> callback;
    // PC extra: the text as the device in use has it (devicetext.h), what is measured and printed; `text` stays the game's
    std::u16string shown;
    HudString(const std::u16string& s, int font, unsigned frames, int hjust, int vjust, bool flag, int printWidth);
    bool refresh(int printWidth);          // the device may have changed: true with other words (measured again)
    std::shared_ptr<Sprite> print(int width, unsigned justification) const;   // cHudString::Print(int, int)
};

// cDynamicHudElement
class Element {
public:
    virtual ~Element() = default;
    virtual void initializeForFirstUse() {}
    virtual void updateDimensions(int& w, int& h, int globalJustify, bool paused) = 0;
    virtual void reposition(int x, int y, int w, int h) = 0;
    virtual void beginCollapse() = 0;
    virtual bool hasCollapsed() = 0;
    virtual void endCollapse() = 0;
    virtual int horizontalAlignment() = 0;
    virtual int verticalAlignment() = 0;
    virtual int xCoordWhenNotAligned() = 0;
    virtual int leftRightAlignBorder() { return 8; }
    virtual bool areTouchesToBeHeeded() { return false; }
    virtual void heedTouchEvent() {}
};

// cTextWithBox<T> on cEasyClearAndRemoveTextQueue<T>: a queue of strings shown one at a time in a box that grows to
// each string's height; the box's own look is the subclass's
class TextWithBox : public Element {
public:
    TextWithBox(int x, int printWidth, int width, float speed)
        : printWidth_(printWidth), x_(x), width_(width), speed_(speed) {}
    void add(std::unique_ptr<HudString> s, bool showNow = false);   // cHudTextQueue::Add (onto the tail, or the head)
    void clearQueue();                     // cEasyClearAndRemoveTextQueue::ClearQueue
    void remove(const std::u16string& text);   // the current string if it is this one, else the first such queued one
    HudString* findInQueue(const std::u16string& text);   // the current string or a queued one
    HudString* current() const { return current_.get(); }
    HudString* head() const { return queue_.empty() ? nullptr : queue_.front().get(); }
    void dropHead() { if (!collapsing_ && !queue_.empty()) queue_.pop_front(); }   // PluckQueueHead and delete
    void markForNotClear(const std::u16string& text) {
        for (auto& s : queue_) if (s->text == text) { s->keep = true; break; }
        if (current_ && current_->text == text) current_->keep = true;
    }
    int state() const { return state_; }
    int printWidth() const { return printWidth_; }

    void updateDimensions(int& w, int& h, int globalJustify, bool paused) override;
    void reposition(int x, int y, int w, int h) override;
    void beginCollapse() override { collapsing_ = true; collapseRequested_ = true; }
    bool hasCollapsed() override { return state_ == 0; }
    void endCollapse() override { collapsing_ = false; }
    int horizontalAlignment() override { return hAlign_; }
    int verticalAlignment() override { return vAlign_; }
    int xCoordWhenNotAligned() override { return x_; }

protected:
    virtual int computeBoxHeight(const HudString& s) = 0;
    virtual void beginBoxFadeOn(HudString& s) = 0;
    virtual bool boxFadeOn() = 0;
    virtual void endBoxFadeOn() = 0;
    virtual void beginBoxFadeOff() = 0;
    virtual bool boxFadeOff() = 0;
    virtual void endBoxFadeOff() = 0;
    virtual void repositionBox(HudString& s, int x, int y, int w, int h) = 0;
    virtual unsigned printJustification(int globalJustify, const HudString& s) = 0;
    virtual void resizeBox() {}            // PC extra: the string on screen has other words, and maybe another height
    std::shared_ptr<Sprite> sprite_;       // +0x68: the printed string
    std::unique_ptr<HudString> current_;   // +0x40
private:
    void commitToNextText();
    void printCurrent(int globalJustify);
    void followDevice(int globalJustify);  // PC extra
    unsigned textRevision_ = 0;            // DeviceText::Revision() the strings are worded for
    std::list<std::unique_ptr<HudString>> queue_;
    int printWidth_;                       // +0x38
    bool collapsing_ = false;              // +0x3C
    int state_ = 0;                        // +0x50
    int x_, width_;                        // +0x54, +0x58
    float height_ = 0.f, target_ = 0.f;    // +0x5C, +0x60
    float speed_;                          // +0x64
    int hAlign_ = 0, vAlign_ = 0;          // +0x70, +0x74
    bool collapseRequested_ = false;       // +0x78
};

// cObjectiveText: no box drawn, its fades are the string shown and hidden
class ObjectiveText : public TextWithBox {
public:
    ObjectiveText() : TextWithBox(0xD5, 0x257, 0x32B, 5.f) {}
    int leftRightAlignBorder() override { return 0xB; }
protected:
    int computeBoxHeight(const HudString& s) override { return s.height + 6; }
    void beginBoxFadeOn(HudString&) override { if (sprite_) sprite_->show(true); }
    bool boxFadeOn() override { return true; }
    void endBoxFadeOn() override {}
    void beginBoxFadeOff() override { if (sprite_) sprite_->show(false); }
    bool boxFadeOff() override { return true; }
    void endBoxFadeOff() override {}
    void repositionBox(HudString& s, int x, int y, int w, int h) override;
    unsigned printJustification(int globalJustify, const HudString& s) override;
};

// cHelpText_DynamicHudElement: the box is a column of SS_AlwaysLoaded pieces (0x27 on top, 0x26 in sixteens, 0x25
// below) that opens and closes by its height, with the string's icon beside the text
class HelpText : public TextWithBox {
public:
    HelpText() : TextWithBox(0xD5, 0x21B, 0x257, 5.f) {}
    void initializeForFirstUse() override;
    void updateDimensions(int& w, int& h, int globalJustify, bool paused) override;
    bool wasTouched() const { return touched_; }
    bool areTouchesToBeHeeded() override { return state() == 4; }
    // HeedTouchEvent: the string's callback, else it goes at the next update and the box counts as touched
    void heedTouchEvent() override;
    std::function<void(int sfx, int volume)> playHudSfx;   // cAudioManager::PlayHudSfx
protected:
    int computeBoxHeight(const HudString& s) override { return middleSections(s) * 16 + 32; }
    void beginBoxFadeOn(HudString& s) override;
    bool boxFadeOn() override;
    void endBoxFadeOn() override { if (sprite_) sprite_->show(true); }
    void beginBoxFadeOff() override { if (sprite_) sprite_->show(false); }
    bool boxFadeOff() override;
    void endBoxFadeOff() override { showBoxSprites(false); }
    void repositionBox(HudString& s, int x, int y, int w, int h) override;
    unsigned printJustification(int, const HudString&) override { return 0x4000; }
    void resizeBox() override;
private:
    static int middleSections(const HudString& s);   // CalculateMiddleSections
    void showBoxSprites(bool on);
    std::shared_ptr<Sprite> top_, bottom_, icon_, middle_[15];   // +0x80, +0x100, +0x108, +0x88..
    int middles_ = 0;                      // +0x7C
    float boxAlpha_ = 0.f;                 // +0x110
    bool touched_ = false;                 // +0x114
};

// cDynamicHudLayout
class Layout {
public:
    explicit Layout(std::vector<Element*> elements, int top) : elements_(std::move(elements)), dims_(elements_.size()),
                                                               top_(top) {}
    // touch: a press this frame in the HUD's aspect-corrected 1024 x 768 space (y down), or null.
    // runningAppBottom: the active PDA app's +0x188 HUD boundary; null when no app is running.
    void updateAndLayout(bool paused, const int* touch = nullptr, const int* runningAppBottom = nullptr, bool padTouch = false);
    void switchGlobalAlignment(int h, int v);
    void resetGlobalAlignment() { switchGlobalAlignment(0, 0); }
    int lastBottomY() const { return lastBottom_; }
    int pendingH() const { return pendingH_; }   // the alignment the next switch applies (tests)
    int pendingV() const { return pendingV_; }
private:
    struct Dims { int x = 0, y = 0, w = 0, h = 0; };
    std::vector<Element*> elements_;
    std::vector<Dims> dims_;
    int state_ = 0;                        // +0
    int globalH_ = 0, globalV_ = 0;        // +0x20, +0x24
    int pendingH_ = 0, pendingV_ = 0;      // +0x28, +0x2C
    int top_;                              // +0x30
    int lastBottom_ = 0;                   // +0x34
    bool firstUse_ = true;                 // +0x38
};

// cScriptText in a cScriptTextQueue (the win/lose line, ...): a string printed at its place for a number of frames,
// the queue's head on screen
struct ScriptText {
    ~ScriptText() { remove(); }            // native ownership also unlinks its retained render sprite
    std::u16string text;                   // +0x20
    int16_t x = 0, y = 0;                  // +0x30, +0x32
    uint16_t frames = 0, total = 0;        // +0x34, +0x36 (0: until removed)
    uint16_t width = 0x3F8;                // +0x38: TextSize's (with the wrap given before Init)
    uint8_t height = 0;                    // +0x3A
    bool flashing = false;                 // +0x3B
    int font = 0;                          // +0x3C
    bool centred = false;                  // +0x3E
    unsigned ortho = 8;                   // projection captured by the typed info-text caller at first Print
    std::shared_ptr<Sprite> sprite;        // +0x28
    // cScriptText::Init(.., text, x, y, frames, font, flashing, centred): its width and height at this text scale
    void init(const std::u16string& s, int px, int py, unsigned n, int f, bool flash, bool centre);
    void print();                          // ordinary/zone projections and nonflashing sprite path
    void setPosition(int px, int py);      // cScriptText::SetPosition
    void remove();                         // cScriptText::Remove
};

class ScriptTextQueue {
public:
    void add(std::unique_ptr<ScriptText> t, bool now);   // cScriptTextQueue::Add: now (or into an empty queue) shown
    void update(bool paused);              // cScriptTextQueue::Update
    void clear();
    ScriptText* top() { return list_.empty() ? nullptr : list_.front().get(); }   // GetTopScriptText
private:
    std::list<std::unique_ptr<ScriptText>> list_;
    friend struct HudInfoTestAccess;
};

// HUDText
class Hud {
public:
    Hud() : layout_({&objective_, &help_}, 0x28) {}
    // Nonflashing info text in the ordinary HUD projection, used by the safehouse zone-name print.
    void printText(const std::u16string& text, int x, int y, int font, unsigned frames, int wrapWidth);
    // Save's scoped SetPhoneTextScale / zone-text PrintText / RestorePhoneTextScale(1) sequence.
    void printZoneText(const std::u16string& text, int x, int y, int font, unsigned frames, int wrapWidth, float scale);
    void clearAllPrintTexts() { info_.clear(); } // HUDText::ClearAllPrintTexts
    // Resolved navigation name; retains allocation and OS-query order before initializing the queue entry.
    void displayMisc(const std::u16string& text, bool extraColours);
    // The misc part of UpdateText runs after player zone admission and before physical integration.
    void updateMisc(bool paused, float widescreenAmount, int8_t widescreenDirection);
    // HUDText::DisplayObjective(text, font, frames, .., clear, ..): font 2, the queue cleared first if asked
    // inBorder: a cutscene running with its widescreen bars coming in or out in full: centred in the bottom bar
    // (inCutscene is the string's +0x25 flag)
    void displayObjective(const std::u16string& text, unsigned frames, bool clear, bool inBorder = false,
                          bool inCutscene = false);
    void switchGlobalAlignment(int h, int v) { layout_.switchGlobalAlignment(h, v); }   // HUDText's, by the scripts
    void deleteQueue() { objective_.clearQueue(); }   // HUDText::DeleteQueue
    void deleteQueue(const std::u16string& text) { objective_.remove(text); }   // the one with a text: that text alone
    void deleteCurrentObjective();
    bool objectiveShown() const { return objective_.current() != nullptr; }
    bool isObjectiveBeingDisplayed() const { return objective_.state() == 4; }
    // HUDText::DisplayHelp(text, font, frames, showNow, clear, .., callback, 0, 0): font 2; the same text again
    // only refreshes it
    void displayHelp(const std::u16string& text, unsigned frames, bool showNow, bool clear,
                     std::function<void()> callback = nullptr);
    // HUDText::DisplayHelp's justification with the cPda app of type runningAppType running: at 0x3C or more the
    // global alignment switches to h and the entry of v in the table (the sinking car's call: h 1, v 3)
    void displayHelpAligned(const std::u16string& text, unsigned frames, bool showNow, bool clear,
                            std::function<void()> callback, int h, int v, int runningAppType);
    // cPdaApp::OnFinished for the apps of type 0x34 and up (the minigames): their help goes and the alignment they
    // asked for goes back, or every help after them would stay at the left edge, on the radar
    void appFinished() { help_.clearQueue(); layout_.resetGlobalAlignment(); }
    void clearHelp();                      // HUDText::ClearHelp
    void deleteCurrentHelp();              // HUDText::DeleteCurrentHelp
    const std::u16string* currentHelp() const;   // HUDText::GetCurrentHelp
    void resetCurrentHelpTimer();          // HUDText::ResetCurrentHelpTimer
    HelpText& help() { return help_; }
    ObjectiveText& objective() { return objective_; }
    const Layout& layout() const { return layout_; }   // g_DynamicHud (tests)
    // HUDText::DisplayWinLose(text, reason, font, frames, now, clearObjectives, ..): centred on the screen at the
    // phone text scale 1.5, the reason line under it (in font 3 with reasonFont, else 0)
    void displayWinLose(const std::u16string& text, int font, unsigned frames, bool now, bool clearObjectives) {
        displayWinLose(text, {}, font, frames, now, clearObjectives, false);
    }
    void displayWinLose(const std::u16string& text, const std::u16string& reason, int font, unsigned frames, bool now,
                        bool clearObjectives, bool reasonFont);
    // HUDText::DisplayBustedWasted(text, font, frames, now, clearObjectives): centred by its width on the screen, or
    // just above the middle with a win / lose line up (which then sits at the middle)
    void displayBustedWasted(const std::u16string& text, int font, unsigned frames, bool now, bool clearObjectives);
    // HUDText::SetMissionTitle(id) with the global text's string for it: a cScriptText at the top left (centred for
    // the four ids 0x336, 0x337, 0x338 and 0x34A) for 240 frames in the zone-text projection, faded in and out
    void setMissionTitle(const std::u16string& text, unsigned id);
    void removeMissionTitle() { missionName_.clear(); }   // HUDText::RemoveMissionTitle
    bool isMissionTitleDisplayed() { return missionName_.top() != nullptr; }   // HUDText::IsMissionTitleDisplayed
    // Supported script-text queues precede g_DynamicHud, in the original relative order.
    // Not ported: UpdateText's dialog queue, the dialog text's place, and the help-input flags
    // (the corresponding native queues, app visibility and script HUD flags are absent).
    // padTouch: the pad's buttons that touch a box wherever it is (PadInput_TouchesHud)
    void update(bool paused, const int* touch = nullptr, const int* runningAppBottom = nullptr, bool padTouch = false) {
        winLose_.update(paused);
        winLoseReason_.update(paused);
        bustedWasted_.update(paused);
        missionName_.update(paused);
        info_.update(paused);
        fadeMissionTitle(paused);
        layout_.updateAndLayout(paused, touch, runningAppBottom, padTouch);
        // HUDText::UpdateText's help box: with a touch required (+0) it is being touched (+1) the frame the help box
        // was (cHelpText_DynamicHudElement::WasTouched), else not.
        // The left shoulder and the D-pad's up (cPlayer::GetPad +0xC bits 9 and 6, for the help 0x36E) come here as a
        // touch of the box: Layout::updateAndLayout's padTouch.
        // Not ported: the left shoulder's press alone (cPlayer::GetPad +0xE bit 9), for the other helps: in the port
        // that press already changes the weapon, and a pickup asks for this touch to swap the weapon in hand.
        beingTouched_ = touchRequired_ && help_.wasTouched();
    }
    void setTextBoxTouchedRequired(bool on) { touchRequired_ = on; }   // HUDText::SetTextBoxTouchedRequired
    bool isTextBoxBeingTouched() const { return beingTouched_; }       // HUDText::IsTextBoxBeingTouched
    // PC extra: a help box is up that waits for a touch, which a key can then give it (Game::key)
    bool boxTakesTouch() {
        return help_.areTouchesToBeHeeded() && help_.current() && (touchRequired_ || help_.current()->callback);
    }
    // HUDText::SetPrimaryObjective: a new branch of the brief, not a text on screen
    void setPrimaryObjective(const std::u16string& text, bool clearObjectives) {
        if (clearObjectives) objective_.clearQueue();
        brief.setPrimaryObjective(text);
    }
    MissionBrief brief;                    // m_MissionBriefTree
private:
    void addMiscText(std::unique_ptr<ScriptText> text, const std::u16string& value,
                     uint32_t screenWidth, uint32_t heightDivisor);
    void addInfoText(const std::u16string& text, int x, int y, int font, unsigned frames, int wrapWidth, unsigned ortho);
    ObjectiveText objective_;
    HelpText help_;
    Layout layout_;
    ScriptTextQueue winLose_;              // m_WinLoseTextQueue
    ScriptTextQueue winLoseReason_;        // m_WinLoseReasonTextQueue
    ScriptTextQueue bustedWasted_;         // m_BustedWastedTextQueue
    ScriptTextQueue info_;                 // m_InfoTextQueue: its entries may be displayed concurrently
    ScriptTextQueue misc_;                 // m_MiscTextQueue: latest area name interrupts the previous head
    ScriptTextQueue missionName_;          // m_MissionNameTextQueue
    bool touchRequired_ = false;           // HUDText +0
    bool beingTouched_ = false;            // HUDText +1
    int titleFade_ = 0;                    // dword_1080248: 0 the title's alpha to 0, 1 fading in, 2 fading out, 3 done
    void fadeMissionTitle(bool paused);
    friend struct HudInfoTestAccess;
};

}

/*
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * FontDaw
 * The notation-first DAW
 *
 * Copyright (C) 2026 FontDaw contributors
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 3 as
 * published by the Free Software Foundation.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

// FontDaw (FD-273, GitHub #569): MIDI keyboard input, driven through NotationMidiInput as the
// MIDI port delivers it, on a real score. The timers of NotationMidiInput run on the ticker of
// the event loop, which the test turns by hand.

#include <chrono>
#include <thread>

#include <gmock/gmock.h>

#include "accessibility/iaccessibilitycontroller.h"
#include "global/itickerprovider.h"
#include "modularity/ioc.h"

#include "midi/midievent.h"

#include "engraving/tests/utils/scorerw.h"

#include "engraving/dom/chord.h"
#include "engraving/dom/fontdawaudiostaff.h"
#include "engraving/dom/masterscore.h"
#include "engraving/dom/measure.h"
#include "engraving/dom/note.h"
#include "engraving/dom/part.h"
#include "engraving/dom/segment.h"
#include "engraving/dom/staff.h"

#include "notation/inotationinteraction.h"
#include "notation/inotationmidiinput.h"
#include "notation/inotationnoteinput.h"
#include "notation/internal/notation.h"
#include "notation/tests/mocks/clipboardmock.h"
#include "notation/tests/mocks/notationconfigurationmock.h"
#include "notation/tests/mocks/selectinstrumentsscenariomock.h"
#include "playback/tests/mocks/playbackcontrollermock.h"
#include "rcommand/tests/mocks/commanddispatchermock.h"

using namespace ::testing;
using namespace muse;
using namespace mu::engraving;
using namespace mu::notation;

namespace {
const String TEST_SCORE_PATH(u"data/test.mscx");
const std::string TEST_MODULE("notation_utests");
const modularity::IoCID TEST_CONTEXT_ID = 2;

//! Note input announces its state; the test only needs somewhere to send it
class AccessibilityControllerStub : public muse::accessibility::IAccessibilityController
{
public:
    void reg(muse::accessibility::IAccessible*) override {}
    void unreg(muse::accessibility::IAccessible*) override {}
    bool isReg(muse::accessibility::IAccessible*) const override { return false; }
    void announce(const QString&) override {}
    QString announcement() const override { return QString(); }
    const muse::accessibility::IAccessible* accessibleRoot() const override { return nullptr; }
    const muse::accessibility::IAccessible* lastFocused() const override { return nullptr; }
    bool needToVoicePanelInfo() const override { return false; }
    QString currentPanelAccessibleName() const override { return QString(); }
    bool isEnabled() const override { return false; }
    void setIgnoreQtAccessibilityEvents(bool) override {}
};

//! What the real playback does with the items it is given (PlaybackEventsRenderer): it reads their place
//! in the score, through the chord's segment. The reported crash (#569) was Segment::tick() called on a
//! chord whose parent was not a segment, from Note::playingTpc() via Note::ottaveCapoFret().
void touchItems(const std::vector<const EngravingItem*>& items)
{
    for (const EngravingItem* item : items) {
        ASSERT_TRUE(item);
        if (item->isNote()) {
            const Note* note = toNote(item);
            ASSERT_TRUE(note->chord());
            const EngravingObject* chordParent = note->chord()->ownershipParent();
            ASSERT_TRUE(chordParent && chordParent->isSegment()) << "the played note's chord has no segment";
            (void)note->playingTpc();
            (void)note->ppitch();
            (void)note->userVelocity();
        }
        (void)item->tick();
        (void)item->track();
        (void)item->part();
    }
}
}

class Notation_FontDawMidiInputTests : public ::testing::Test
{
protected:
    void SetUp() override
    {
        m_iocCtx = std::make_shared<modularity::Context>(TEST_CONTEXT_ID);

        m_selectInstrumentScenario = std::make_shared<NiceMock<SelectInstrumentsScenarioMock> >();
        modularity::ioc(m_iocCtx)->registerExport<ISelectInstrumentsScenario>(TEST_MODULE, m_selectInstrumentScenario);

        m_playback = std::make_shared<NiceMock<mu::playback::PlaybackControllerMock> >();
        modularity::ioc(m_iocCtx)->registerExport<mu::playback::IPlaybackController>(TEST_MODULE, m_playback);
        ON_CALL(*m_playback, playElements(_, _, _)).WillByDefault(Invoke([this](const std::vector<const EngravingItem*>& items,
                                                                                   const mu::playback::IPlaybackController::PlayParams&,
                                                                                   bool) {
            touchItems(items);
            ++m_playCount;
        }));

        modularity::ioc(m_iocCtx)->registerExport<muse::accessibility::IAccessibilityController>(
            TEST_MODULE, std::make_shared<AccessibilityControllerStub>());

        m_dispatcher = std::make_shared<NiceMock<rcommand::CommandDispatcherMock> >();
        modularity::ioc(m_iocCtx)->registerExport<rcommand::ICommandDispatcher>(TEST_MODULE, m_dispatcher);
        ON_CALL(*m_dispatcher, dispatch(_, _)).WillByDefault(Invoke([](const rcommand::Request&, bool) {
            return async::make_promise<rcommand::Response>([](auto resolve, auto) {
                return resolve(rcommand::Response());
            });
        }));

        m_configuration = std::make_shared<NiceMock<NotationConfigurationMock> >();
        modularity::globalIoc()->registerExport<INotationConfiguration>(TEST_MODULE, m_configuration);
        // The app's defaults (NotationConfiguration::init)
        ON_CALL(*m_configuration, useMidiVelocityAndDurationDuringNoteInput()).WillByDefault(Return(true));
        ON_CALL(*m_configuration, startNoteInputAtSelectedNoteRestWhenPressingMidiKey()).WillByDefault(Return(true));
        ON_CALL(*m_configuration, delayBetweenNotesInRealTimeModeMilliseconds()).WillByDefault(Return(100));

        m_clipboard = std::make_shared<NiceMock<ClipboardMock> >();
        modularity::globalIoc()->registerExport<IClipboard>(TEST_MODULE, m_clipboard);

        m_score.reset(ScoreRW::readScore(TEST_SCORE_PATH));
        m_notation = std::make_shared<Notation>(nullptr, m_iocCtx, m_score.get());
    }

    void TearDown() override
    {
        m_notation.reset();
        m_score.reset();

        modularity::globalIoc()->unregister<INotationConfiguration>(TEST_MODULE);
        modularity::globalIoc()->unregister<IClipboard>(TEST_MODULE);
        modularity::removeIoC(m_iocCtx);
    }

    void key(int pitch, bool on, int velocity = 80)
    {
        muse::midi::Event ev;
        ev.setMessageType(muse::midi::Event::MessageType::ChannelVoice10);
        ev.setOpcode(on ? muse::midi::Event::Opcode::NoteOn : muse::midi::Event::Opcode::NoteOff);
        ev.setNote(pitch);
        ev.setVelocity7(on ? velocity : 0);
        m_notation->midiInput()->onMidiEventReceived(ev);
    }

    //! A controller as a keyboard's wheels, touch strips and pedal send it
    void controller(muse::midi::Event::Opcode opcode, uint8_t index, uint32_t data)
    {
        muse::midi::Event ev;
        ev.setMessageType(muse::midi::Event::MessageType::ChannelVoice10);
        ev.setOpcode(opcode);
        if (opcode == muse::midi::Event::Opcode::ControlChange) {
            ev.setIndex(index);
        }
        ev.setData(data);
        m_notation->midiInput()->onMidiEventReceived(ev);
    }

    //! What a keyboard with touch strips sends around a key press (GitHub #569): touch strips as pitch bend
    //! and mod wheel, the sustain pedal, aftertouch (not taken by MIDI input), mixed into the same queue
    void keyWithControllers(int pitch)
    {
        using Opcode = muse::midi::Event::Opcode;
        controller(Opcode::PitchBend, 0, 9000);
        controller(Opcode::ControlChange, 1, 64);   // mod wheel
        key(pitch, true, 100);
        controller(Opcode::ChannelPressure, 0, 30);
        controller(Opcode::ControlChange, 64, 127); // sustain pedal
        runEventLoop();
        controller(Opcode::PitchBend, 0, 8192);
        key(pitch, false);
        controller(Opcode::ControlChange, 64, 0);
        runEventLoop();
    }

    //! Turns the event loop for a while, so the timers of NotationMidiInput fire
    void runEventLoop(std::chrono::milliseconds duration = std::chrono::milliseconds(60))
    {
        auto ticker = modularity::globalIoc()->resolve<ITickerProvider>(TEST_MODULE);
        ASSERT_TRUE(ticker);
        const auto end = std::chrono::steady_clock::now() + duration;
        while (std::chrono::steady_clock::now() < end) {
            ticker->process();
            std::this_thread::sleep_for(std::chrono::milliseconds(4));
        }
    }

    void press(int pitch)
    {
        key(pitch, true);
        runEventLoop();
    }

    void release(int pitch)
    {
        key(pitch, false);
        runEventLoop();
    }

    void makeFirstPartAudio()
    {
        m_score->parts().front()->instrument()->setId(String(FONTDAW_AUDIO_INSTRUMENT_ID));
        ASSERT_TRUE(isAudioStaff(m_score->staff(0)));
    }

    void selectFirstChordRest()
    {
        Segment* segment = m_score->firstMeasure()->first(SegmentType::ChordRest);
        m_notation->interaction()->select({ segment->element(0) }, SelectType::SINGLE);
    }

    void startNoteInput(NoteInputMethod method)
    {
        selectFirstChordRest();
        m_notation->interaction()->noteInput()->startNoteInput(method, false);
        ASSERT_TRUE(m_notation->interaction()->noteInput()->isNoteInputMode());
    }

    modularity::ContextPtr m_iocCtx;
    std::shared_ptr<NiceMock<SelectInstrumentsScenarioMock> > m_selectInstrumentScenario;
    std::shared_ptr<NiceMock<mu::playback::PlaybackControllerMock> > m_playback;
    std::shared_ptr<NiceMock<rcommand::CommandDispatcherMock> > m_dispatcher;
    std::shared_ptr<NiceMock<NotationConfigurationMock> > m_configuration;
    std::shared_ptr<NiceMock<ClipboardMock> > m_clipboard;
    std::unique_ptr<MasterScore> m_score;
    std::shared_ptr<Notation> m_notation;
    int m_playCount = 0;
};

//! Not in note input, nothing selected, nothing entered since the score was opened (FD-273, GitHub #569):
//! the input state has no last segment, and a key plays a preview note whose chord must still sit on a
//! segment (the reported crash (#569): the first key after opening a score)
TEST_F(Notation_FontDawMidiInputTests, KeyWithoutNoteInputPlaysPreview)
{
    ASSERT_FALSE(m_score->inputState().lastSegment());
    press(60);
    release(60);
    EXPECT_GE(m_playCount, 1);
}

//! Not in note input, a note or rest selected: the key starts note input (the app's default)
//! (The command dispatcher is a mock here, so note input does not start and the key plays a preview.) A selected
//! note or rest gives the input state a last segment: the workaround for FD-273 before the fix.
TEST_F(Notation_FontDawMidiInputTests, KeyWithSelectionWithoutNoteInput)
{
    selectFirstChordRest();
    ASSERT_TRUE(m_score->inputState().lastSegment());
    press(60);
    release(60);
}

//! Not in note input, the score's first staff is an audio staff
TEST_F(Notation_FontDawMidiInputTests, KeyWithoutNoteInputOnAudioStaff)
{
    makeFirstPartAudio();
    press(60);
    release(60);
}

TEST_F(Notation_FontDawMidiInputTests, KeysInStepTimeNoteInput)
{
    startNoteInput(NoteInputMethod::BY_NOTE_NAME);
    press(60);
    release(60);
    press(62);
    press(64); // legato: the next key before the last is released
    release(62);
    release(64);
    EXPECT_GE(m_playCount, 3);
}

TEST_F(Notation_FontDawMidiInputTests, KeysInInputByDuration)
{
    startNoteInput(NoteInputMethod::BY_DURATION);
    press(60);
    release(60);
}

TEST_F(Notation_FontDawMidiInputTests, KeysInRealtimeAuto)
{
    startNoteInput(NoteInputMethod::REALTIME_AUTO);
    key(60, true);
    runEventLoop(std::chrono::milliseconds(400));
    key(60, false);
    runEventLoop(std::chrono::milliseconds(300));
}

TEST_F(Notation_FontDawMidiInputTests, KeysInRealtimeManual)
{
    startNoteInput(NoteInputMethod::REALTIME_MANUAL);
    press(60);
    m_notation->midiInput()->onRealtimeAdvance();
    runEventLoop(std::chrono::milliseconds(200));
    release(60);
    m_notation->midiInput()->onRealtimeAdvance();
    runEventLoop(std::chrono::milliseconds(200));
}

//! The notation goes away while a key is held and an event is queued (a project is closed): its MIDI input and
//! timers go with it
TEST_F(Notation_FontDawMidiInputTests, NotationClosedWhileKeyHeld)
{
    selectFirstChordRest();
    press(60);
    key(62, true); // queued, the timer not yet fired
    m_notation.reset();
    runEventLoop();
}

//! A key with the controllers a keyboard sends around it, without note input
TEST_F(Notation_FontDawMidiInputTests, KeyWithControllersWithoutNoteInput)
{
    keyWithControllers(60);
    keyWithControllers(64);
}

//! The same with an audio staff first in the score
TEST_F(Notation_FontDawMidiInputTests, KeyWithControllersOnAudioStaff)
{
    makeFirstPartAudio();
    keyWithControllers(60);
}

//! The same in note input
TEST_F(Notation_FontDawMidiInputTests, KeyWithControllersInStepTimeNoteInput)
{
    startNoteInput(NoteInputMethod::BY_NOTE_NAME);
    keyWithControllers(60);
    keyWithControllers(62);
}

//! Only controllers (a touch strip moved with no key down)
TEST_F(Notation_FontDawMidiInputTests, ControllersOnly)
{
    controller(muse::midi::Event::Opcode::PitchBend, 0, 12000);
    controller(muse::midi::Event::Opcode::ControlChange, 1, 100);
    runEventLoop();
}

//! FD-277: real-time input starts single shots (100 ms, and 500 ms in manual mode) that call into the MIDI input.
//! The notation, and with it its MIDI input, is closed before they fire; they must go with it (ASan: no use after free)
TEST_F(Notation_FontDawMidiInputTests, NotationClosedRightAfterRealtimeAdvance)
{
    startNoteInput(NoteInputMethod::REALTIME_MANUAL);
    press(60);
    m_notation->midiInput()->onRealtimeAdvance();
    m_notation.reset();
    runEventLoop(std::chrono::milliseconds(700));
}

TEST_F(Notation_FontDawMidiInputTests, NotationClosedRightAfterRealtimeAutoKey)
{
    startNoteInput(NoteInputMethod::REALTIME_AUTO);
    key(60, true);
    runEventLoop(std::chrono::milliseconds(150)); // the key is processed and real time starts
    m_notation.reset();
    runEventLoop(std::chrono::milliseconds(700));
}

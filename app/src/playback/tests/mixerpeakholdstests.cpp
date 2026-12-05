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

#include <gtest/gtest.h>
#include <gmock/gmock.h>

#include <algorithm>
#include <map>
#include <vector>

#include "async/processevents.h"
#include "modularity/ioc.h"

#include "internal/mixerpeakholds.h"

#include "mocks/playbackcontrollermock.h"
#include "mocks/playbackmock.h"

using ::testing::_;
using ::testing::NiceMock;
using ::testing::Return;

using namespace mu::playback;
using namespace muse;
using namespace muse::audio;

//! FontDaw (FD-236): the Mixer's peak holds, kept per track while the Mixer panel is closed
class Playback_MixerPeakHoldsTests : public ::testing::Test, public async::Asyncable
{
protected:
    void SetUp() override
    {
        m_playback = std::make_shared<NiceMock<PlaybackMock> >();
        m_controller = std::make_shared<NiceMock<PlaybackControllerMock> >();

        m_iocCtx = std::make_shared<modularity::Context>(42);
        modularity::ioc(m_iocCtx)->registerExport<IPlayback>("playback_test", m_playback);
        modularity::ioc(m_iocCtx)->registerExport<IPlaybackController>("playback_test", m_controller);

        ON_CALL(*m_playback, trackAdded()).WillByDefault(Return(m_trackAdded));
        ON_CALL(*m_playback, trackRemoved()).WillByDefault(Return(m_trackRemoved));
        ON_CALL(*m_controller, playbackInitedChanged()).WillByDefault(Return(m_playbackInitedChanged));
        ON_CALL(*m_controller, isPlaybackInited()).WillByDefault(Return(false));

        ON_CALL(*m_playback, signalChanges(_)).WillByDefault([this](const TrackId trackId) {
            m_requested.push_back(trackId);
            AudioSignalChanges ch = m_signals[trackId];
            return async::make_promise<AudioSignalChanges>([ch](auto resolve, auto) {
                return resolve(ch);
            });
        });
        ON_CALL(*m_playback, trackIdList()).WillByDefault([this]() {
            TrackIdList ids = m_engineTracks;
            return async::make_promise<TrackIdList>([ids](auto resolve, auto) {
                return resolve(ids);
            });
        });

        m_holds = std::make_shared<MixerPeakHolds>(m_iocCtx);
        m_holds->peakHoldChanged().onReceive(this, [this](const TrackId trackId) {
            m_changed.push_back(trackId);
        });
    }

    void TearDown() override
    {
        m_holds->deinit();
        m_holds = nullptr;
        drain();
        modularity::removeIoC(m_iocCtx);
    }

    static void drain()
    {
        for (int i = 0; i < 10; ++i) {
            async::processMessages();
        }
    }

    //! What the engine sends for a track: its level in dBFS on the left and right channels
    void sendLevels(TrackId trackId, float left, float right)
    {
        AudioSignalValuesMap values;
        values[0] = AudioSignalVal { volume_dbfs_t::make(left) };
        values[1] = AudioSignalVal { volume_dbfs_t::make(right) };
        m_signals[trackId].send(values);
        drain();
    }

    std::shared_ptr<NiceMock<PlaybackMock> > m_playback;
    std::shared_ptr<NiceMock<PlaybackControllerMock> > m_controller;
    modularity::ContextPtr m_iocCtx;
    std::shared_ptr<MixerPeakHolds> m_holds;

    async::Channel<TrackId> m_trackAdded;
    async::Channel<TrackId> m_trackRemoved;
    async::Channel<bool> m_playbackInitedChanged;
    std::map<TrackId, AudioSignalChanges> m_signals;
    TrackIdList m_engineTracks;

    std::vector<TrackId> m_requested;
    std::vector<TrackId> m_changed;
};

// A track's levels arrive while no Mixer is open: its highest level per channel is held, and stays
// when the level falls
TEST_F(Playback_MixerPeakHoldsTests, AClipWithNoMixerOpenIsHeld)
{
    m_holds->init();
    m_trackAdded.send(7);
    drain();

    sendLevels(7, -20.f, -12.f);
    sendLevels(7, 3.f, -30.f);      // a clip on the left
    sendLevels(7, -40.f, -40.f);

    EXPECT_EQ(m_holds->peakHold(7), (MeterPeakHold { 3.f, -12.f }));
    EXPECT_FALSE(m_holds->peakHold(7).isEmpty());
}

// Levels are clamped to the meter's scale, as the strip shows them
TEST_F(Playback_MixerPeakHoldsTests, TheHoldIsClampedToTheMetersScale)
{
    m_holds->watch(3, m_signals[3]);

    sendLevels(3, 40.f, -200.f);

    EXPECT_EQ(m_holds->peakHold(3), (MeterPeakHold { 12.f, -60.f }));
}

// The master is watched once playback is set up, with every track the engine already has
TEST_F(Playback_MixerPeakHoldsTests, TheMasterAndExistingTracksAreWatchedOncePlaybackIsSetUp)
{
    m_engineTracks = { 4, 5 };
    m_holds->init();
    EXPECT_TRUE(m_requested.empty());

    m_playbackInitedChanged.send(true);
    drain();

    EXPECT_THAT(m_requested, ::testing::UnorderedElementsAre(MASTER_TRACK_ID, 4, 5));

    sendLevels(MASTER_TRACK_ID, -0.5f, 1.f);
    EXPECT_EQ(m_holds->peakHold(MASTER_TRACK_ID), (MeterPeakHold { -0.5f, 1.f }));

    // A track reported twice (added, then listed) is watched once
    m_trackAdded.send(4);
    drain();
    EXPECT_EQ(std::count(m_requested.begin(), m_requested.end(), 4), 1);
}

// Pressing a clip light resets every track's hold, the master's included, and says which changed
TEST_F(Playback_MixerPeakHoldsTests, TheResetClearsEveryHold)
{
    for (TrackId id : { MASTER_TRACK_ID, TrackId(1), TrackId(2), TrackId(3) }) {
        m_holds->watch(id, m_signals[id]);
    }
    sendLevels(MASTER_TRACK_ID, 2.f, 2.f);
    sendLevels(1, -6.f, -60.f);
    sendLevels(2, -24.f, -18.f);
    // track 3 reached nothing
    m_changed.clear();

    m_holds->reset();

    for (TrackId id : { MASTER_TRACK_ID, TrackId(1), TrackId(2), TrackId(3) }) {
        EXPECT_TRUE(m_holds->peakHold(id).isEmpty()) << id;
    }
    EXPECT_THAT(m_changed, ::testing::UnorderedElementsAre(MASTER_TRACK_ID, 1, 2));

    // Nothing held: a second reset says nothing
    m_changed.clear();
    m_holds->reset();
    EXPECT_TRUE(m_changed.empty());

    // Still watched: held again from the next level on
    sendLevels(2, -10.f, -11.f);
    EXPECT_EQ(m_holds->peakHold(2), (MeterPeakHold { -10.f, -11.f }));
}

// A removed track's hold is dropped, and later values on its old channel change nothing
TEST_F(Playback_MixerPeakHoldsTests, RemovingATrackDropsItsHold)
{
    m_holds->init();
    m_trackAdded.send(9);
    drain();
    sendLevels(9, 1.f, 1.f);
    m_changed.clear();

    m_trackRemoved.send(9);
    drain();

    EXPECT_TRUE(m_holds->peakHold(9).isEmpty());
    EXPECT_THAT(m_changed, ::testing::ElementsAre(9));

    sendLevels(9, 5.f, 5.f);
    EXPECT_TRUE(m_holds->peakHold(9).isEmpty());
}

// Playback set up again (another project): every hold goes, the master's too
TEST_F(Playback_MixerPeakHoldsTests, SettingUpPlaybackAgainDropsEveryHold)
{
    ON_CALL(*m_controller, isPlaybackInited()).WillByDefault(Return(true));
    m_engineTracks = { 1 };
    m_holds->init();
    drain();
    sendLevels(MASTER_TRACK_ID, 0.f, 0.f);
    sendLevels(1, -3.f, -3.f);

    m_playbackInitedChanged.send(false);
    drain();

    EXPECT_TRUE(m_holds->peakHold(MASTER_TRACK_ID).isEmpty());
    EXPECT_TRUE(m_holds->peakHold(1).isEmpty());

    sendLevels(1, 6.f, 6.f);
    EXPECT_TRUE(m_holds->peakHold(1).isEmpty());

    // The master stays watched (its stream outlives the project): held again from its next levels,
    // and not requested a second time when playback is set up again
    sendLevels(MASTER_TRACK_ID, -2.f, -3.f);
    EXPECT_EQ(m_holds->peakHold(MASTER_TRACK_ID), (MeterPeakHold { -2.f, -3.f }));

    m_playbackInitedChanged.send(true);
    drain();
    EXPECT_EQ(std::count(m_requested.begin(), m_requested.end(), MASTER_TRACK_ID), 1);
}

// The window closes: every hold and watch goes, and nothing is announced (no Mixer is left)
TEST_F(Playback_MixerPeakHoldsTests, DeinitClearsEverythingSilently)
{
    ON_CALL(*m_controller, isPlaybackInited()).WillByDefault(Return(true));
    m_engineTracks = { 1 };
    m_holds->init();
    drain();
    sendLevels(MASTER_TRACK_ID, 1.f, 1.f);
    sendLevels(1, -5.f, -5.f);
    m_changed.clear();

    m_holds->deinit();

    EXPECT_TRUE(m_changed.empty());
    EXPECT_TRUE(m_holds->peakHold(MASTER_TRACK_ID).isEmpty());
    EXPECT_TRUE(m_holds->peakHold(1).isEmpty());

    // Nothing is watched any more, and an added track is not followed
    sendLevels(1, 3.f, 3.f);
    m_trackAdded.send(2);
    drain();
    EXPECT_TRUE(m_holds->peakHold(1).isEmpty());
    EXPECT_EQ(std::count(m_requested.begin(), m_requested.end(), 2), 0);
}

// Adding a track (an audio track imported while the Mixer is open rebuilds all its strips) leaves the
// other tracks' holds as they were: the rebuilt strips load them again
TEST_F(Playback_MixerPeakHoldsTests, AddingATrackKeepsTheOtherHolds)
{
    ON_CALL(*m_controller, isPlaybackInited()).WillByDefault(Return(true));
    m_engineTracks = { 1 };
    m_holds->init();
    drain();
    sendLevels(MASTER_TRACK_ID, 0.5f, -1.f);
    sendLevels(1, -6.f, 2.f);
    m_changed.clear();

    m_trackAdded.send(8); // the new audio track
    drain();

    EXPECT_EQ(m_holds->peakHold(MASTER_TRACK_ID), (MeterPeakHold { 0.5f, -1.f }));
    EXPECT_EQ(m_holds->peakHold(1), (MeterPeakHold { -6.f, 2.f }));
    EXPECT_TRUE(m_holds->peakHold(8).isEmpty());
    EXPECT_TRUE(m_changed.empty());

    // And the new track is held from its first levels on
    sendLevels(8, -3.f, -4.f);
    EXPECT_EQ(m_holds->peakHold(8), (MeterPeakHold { -3.f, -4.f }));
}

// Master levels of the old project that arrive after its playback stopped (sent before the engine
// stopped, or a ringing tail) leave no hold in the next project
TEST_F(Playback_MixerPeakHoldsTests, LateMasterLevelsOfTheOldProjectAreNotHeldInTheNext)
{
    ON_CALL(*m_controller, isPlaybackInited()).WillByDefault(Return(true));
    m_holds->init();
    drain();
    sendLevels(MASTER_TRACK_ID, -1.f, -1.f);

    m_playbackInitedChanged.send(false);
    drain();
    sendLevels(MASTER_TRACK_ID, 4.f, 4.f); // late, from the old project
    m_playbackInitedChanged.send(true);
    drain();

    EXPECT_TRUE(m_holds->peakHold(MASTER_TRACK_ID).isEmpty());

    // The new project's levels are held
    sendLevels(MASTER_TRACK_ID, -7.f, -8.f);
    EXPECT_EQ(m_holds->peakHold(MASTER_TRACK_ID), (MeterPeakHold { -7.f, -8.f }));
}

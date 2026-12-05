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

#pragma once

#include <map>
#include <set>

#include "async/asyncable.h"
#include "modularity/ioc.h"

#include "audio/main/iplayback.h"

#include "../imixerpeakholds.h"
#include "../iplaybackcontroller.h"

namespace mu::playback {
//! FontDaw (FD-236): see IMixerPeakHolds. Lives as long as the window's playback context, so the holds
//! outlive the Mixer panel and its model. It follows the window's tracks itself: each track the audio
//! engine adds is watched, a removed track's hold is dropped, and everything is dropped when playback
//! is set up again (another project). The master is watched once playback is set up.
class MixerPeakHolds : public IMixerPeakHolds, public muse::Contextable, public muse::async::Asyncable
{
    muse::ContextInject<muse::audio::IPlayback> playback = { this };
    muse::ContextInject<IPlaybackController> controller = { this };

public:
    explicit MixerPeakHolds(const muse::modularity::ContextPtr& iocCtx);

    void init();
    void deinit();

    MeterPeakHold peakHold(muse::audio::TrackId trackId) const override;
    void reset() override;
    muse::async::Channel<muse::audio::TrackId> peakHoldChanged() const override;

    //! The meter values of one track, as init() feeds them from the engine (public for tests)
    void watch(muse::audio::TrackId trackId, muse::audio::AudioSignalChanges signalChanges);
    void forget(muse::audio::TrackId trackId);
    //! Every track's hold and watch goes; the master stays watched (its stream outlives the project),
    //! only its hold is cleared
    void forgetAll();

private:
    void requestSignalChanges(muse::audio::TrackId trackId);
    void clearMasterHold();
    void clearSilently();
    void watchAllTracks();
    void onSignalValues(muse::audio::TrackId trackId, const muse::audio::AudioSignalValuesMap& values);

    bool m_inited = false;
    std::set<muse::audio::TrackId> m_requested;
    std::map<muse::audio::TrackId, muse::audio::AudioSignalChanges> m_watched;
    std::map<muse::audio::TrackId, MeterPeakHold> m_holds;
    muse::async::Channel<muse::audio::TrackId> m_peakHoldChanged;
};
}

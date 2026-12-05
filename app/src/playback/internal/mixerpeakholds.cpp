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

#include "mixerpeakholds.h"

#include <algorithm>

#include "faderscale.h"

using namespace mu::playback;
using namespace muse;
using namespace muse::audio;

MixerPeakHolds::MixerPeakHolds(const modularity::ContextPtr& iocCtx)
    : Contextable(iocCtx)
{
}

void MixerPeakHolds::init()
{
    m_inited = true;

    playback()->trackAdded().onReceive(this, [this](const TrackId trackId) {
        requestSignalChanges(trackId);
    });

    playback()->trackRemoved().onReceive(this, [this](const TrackId trackId) {
        forget(trackId);
    });

    //! Set up again (another project): the old tracks' holds go, and the master's hold is cleared (its
    //! watch stays). Cleared again once the new project is set up: master levels of the old project
    //! still on their way (sent before the engine stopped, or a ringing tail) may have set a hold in
    //! between
    controller()->playbackInitedChanged().onReceive(this, [this](bool inited) {
        if (inited) {
            clearMasterHold();
            watchAllTracks();
        } else {
            forgetAll();
        }
    });

    if (controller()->isPlaybackInited()) {
        watchAllTracks();
    }
}

void MixerPeakHolds::deinit()
{
    //! The window closes: no Mixer is left to tell
    clearSilently();

    if (!m_inited) {
        return;
    }

    m_inited = false;
    playback()->trackAdded().disconnect(this);
    playback()->trackRemoved().disconnect(this);
    controller()->playbackInitedChanged().disconnect(this);
}

MeterPeakHold MixerPeakHolds::peakHold(TrackId trackId) const
{
    auto it = m_holds.find(trackId);
    return it != m_holds.end() ? it->second : MeterPeakHold();
}

void MixerPeakHolds::reset()
{
    std::vector<TrackId> changed;
    for (const auto& [trackId, hold] : m_holds) {
        if (!hold.isEmpty()) {
            changed.push_back(trackId);
        }
    }

    m_holds.clear();

    for (TrackId trackId : changed) {
        m_peakHoldChanged.send(trackId);
    }
}

async::Channel<TrackId> MixerPeakHolds::peakHoldChanged() const
{
    return m_peakHoldChanged;
}

void MixerPeakHolds::watch(TrackId trackId, AudioSignalChanges signalChanges)
{
    auto it = m_watched.find(trackId);
    if (it != m_watched.end()) {
        it->second.disconnect(this);
    }

    m_requested.insert(trackId);
    m_watched[trackId] = signalChanges;

    signalChanges.onReceive(this, [this, trackId](const AudioSignalValuesMap& values) {
        onSignalValues(trackId, values);
    });
}

void MixerPeakHolds::forget(TrackId trackId)
{
    m_requested.erase(trackId);

    auto it = m_watched.find(trackId);
    if (it != m_watched.end()) {
        it->second.disconnect(this);
        m_watched.erase(it);
    }

    if (m_holds.erase(trackId) > 0) {
        m_peakHoldChanged.send(trackId);
    }
}

void MixerPeakHolds::forgetAll()
{
    std::set<TrackId> trackIds = m_requested;
    for (const auto& pair : m_watched) {
        trackIds.insert(pair.first);
    }
    for (const auto& pair : m_holds) {
        trackIds.insert(pair.first);
    }

    for (TrackId trackId : trackIds) {
        if (trackId != MASTER_TRACK_ID) {
            forget(trackId);
        }
    }

    clearMasterHold();
}

void MixerPeakHolds::clearMasterHold()
{
    if (m_holds.erase(MASTER_TRACK_ID) > 0) {
        m_peakHoldChanged.send(MASTER_TRACK_ID);
    }
}

void MixerPeakHolds::clearSilently()
{
    for (auto& pair : m_watched) {
        pair.second.disconnect(this);
    }

    m_watched.clear();
    m_requested.clear();
    m_holds.clear();
}

void MixerPeakHolds::requestSignalChanges(TrackId trackId)
{
    if (m_requested.count(trackId) > 0) {
        return;
    }

    m_requested.insert(trackId);

    playback()->signalChanges(trackId).onResolve(this, [this, trackId](AudioSignalChanges signalChanges) {
        if (!m_inited) {
            return;
        }

        //! Removed (or everything dropped) while the request was on its way
        if (m_requested.count(trackId) == 0 || m_watched.count(trackId) > 0) {
            return;
        }

        watch(trackId, signalChanges);
    });
}

void MixerPeakHolds::watchAllTracks()
{
    requestSignalChanges(MASTER_TRACK_ID);

    playback()->trackIdList().onResolve(this, [this](const TrackIdList& trackIds) {
        if (!m_inited) {
            return;
        }

        for (TrackId trackId : trackIds) {
            requestSignalChanges(trackId);
        }
    });
}

void MixerPeakHolds::onSignalValues(TrackId trackId, const AudioSignalValuesMap& values)
{
    MeterPeakHold hold = peakHold(trackId);

    for (const auto& [channel, value] : values) {
        const float db = std::clamp(static_cast<float>(value.pressure), static_cast<float>(FaderScale::MIN_DB),
                                    static_cast<float>(FaderScale::MAX_DB));
        if (channel == 0) {
            hold.left = std::max(hold.left, db);
        } else {
            hold.right = std::max(hold.right, db); // as the strip's meter: every other channel is the right one
        }
    }

    if (hold == peakHold(trackId)) {
        return;
    }

    m_holds[trackId] = hold;
    m_peakHoldChanged.send(trackId);
}

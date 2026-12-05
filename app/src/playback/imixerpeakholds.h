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

#include "async/channel.h"
#include "audio/common/audiotypes.h"
#include "modularity/imoduleinterface.h"

namespace mu::playback {
//! FontDaw (FD-236): the highest level each meter of a track has reached since the last reset, in dBFS,
//! clamped to the fader's scale (-60..+12). -60 means "nothing reached yet".
struct MeterPeakHold {
    float left = -60.f;
    float right = -60.f;

    bool isEmpty() const { return left <= -60.f && right <= -60.f; }
    bool operator==(const MeterPeakHold& other) const = default;
};

//! FontDaw (FD-236): the Mixer's peak holds, kept per track (and the master, MASTER_TRACK_ID) for as long
//! as the window's playback is set up, whether the Mixer panel is open or not. Fed on the main thread
//! from the same meter values the Mixer shows; nothing is saved in the project.
class IMixerPeakHolds : MODULE_CONTEXT_INTERFACE
{
    INTERFACE_ID(IMixerPeakHolds)

public:
    virtual ~IMixerPeakHolds() = default;

    virtual MeterPeakHold peakHold(muse::audio::TrackId trackId) const = 0;

    //! Back to "nothing reached yet" on every track (pressing a clip light in the Mixer)
    virtual void reset() = 0;

    //! A track's peak hold changed (raised, reset or dropped)
    virtual muse::async::Channel<muse::audio::TrackId> peakHoldChanged() const = 0;
};
}

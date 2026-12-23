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

#include "audiopartrule.h"

#include <algorithm>

#include "engraving/dom/fontdawaudiostaff.h"
#include "engraving/dom/masterscore.h"
#include "engraving/dom/part.h"

#include "../iarrangement.h"
#include "../iarrangementundo.h"
#include "audiopart.h"

#include "log.h"

using namespace mu::engraving;

namespace mu::arrangement {
AudioPartRule::AudioPartRule(std::function<std::shared_ptr<IArrangement>()> arrangement, IArrangementUndo* undo)
    : m_arrangement(std::move(arrangement)), m_undo(undo)
{
}

void AudioPartRule::setScore(MasterScore* score)
{
    m_score = score;
    m_audioPartsBefore.clear();
    m_linksBefore.clear();
    m_began = false;
}

void AudioPartRule::transactionBegan()
{
    m_audioPartsBefore.clear();
    m_linksBefore.clear();
    m_began = false;

    const std::shared_ptr<IArrangement> arrangement = m_arrangement ? m_arrangement() : nullptr;
    if (!m_score || m_applying || !arrangement) {
        return;
    }
    for (const Part* part : m_score->parts()) {
        if (isAudioPart(part)) {
            m_audioPartsBefore.push_back({ part->id(), part, part->partName() });
        }
    }
    for (const Track& track : arrangement->tracks()) {
        m_linksBefore.emplace_back(track.id, track.partId);
    }
    m_began = true;
}

void AudioPartRule::transactionAboutToCommit(Transaction&)
{
    if (!m_began || m_applying || !m_score || !m_undo) {
        return;
    }
    const std::shared_ptr<IArrangement> arrangement = m_arrangement ? m_arrangement() : nullptr;
    if (!arrangement) {
        return;
    }

    auto recordOf = [this](const Part* part) -> const PartRecord* {
        for (const PartRecord& r : m_audioPartsBefore) {
            if (r.part == part && r.id == part->id()) {
                return &r;
            }
        }
        return nullptr;
    };
    auto linkedBefore = [this](ArrTrackId track, const ID& partId) {
        return std::find(m_linksBefore.begin(), m_linksBefore.end(), std::make_pair(track, partId)) != m_linksBefore.end();
    };

    std::vector<const Part*> newParts;
    std::vector<const Part*> renamedParts;
    for (const Part* part : m_score->parts()) {
        if (!isAudioPart(part)) {
            continue;
        }
        const PartRecord* before = recordOf(part);
        if (!before) {
            newParts.push_back(part);
        } else if (before->name != part->partName()) {
            renamedParts.push_back(part);
        }
    }
    // Step 6: a part that was an audio part when the edit began and is not one now (removed, or
    // its instrument replaced through the plug-in API): the track that named it then goes too
    std::vector<ID> removedIds;
    for (const PartRecord& r : m_audioPartsBefore) {
        const bool stillThere = std::any_of(m_score->parts().begin(), m_score->parts().end(), [&r](const Part* p) {
            return p == r.part && p->id() == r.id && isAudioPart(p);
        });
        if (!stillThere) {
            removedIds.push_back(r.id);
        }
    }

    if (newParts.empty() && renamedParts.empty() && removedIds.empty()) {
        return;
    }

    TrackList tracks = arrangement->tracks();
    std::vector<ArrTrackId> removedTracks;
    for (const ID& id : removedIds) {
        for (const Track& track : tracks) {
            if (track.partId == id && linkedBefore(track.id, id)) {
                removedTracks.push_back(track.id);
            }
        }
    }
    tracks.erase(std::remove_if(tracks.begin(), tracks.end(), [&removedTracks](const Track& t) {
        return std::find(removedTracks.begin(), removedTracks.end(), t.id) != removedTracks.end();
    }), tracks.end());

    // The tracks as they will be once stale links are cleared
    std::vector<ArrTrackId> stale;
    for (Track& track : tracks) {
        for (const Part* part : newParts) {
            if (track.partId == part->id() && linkedBefore(track.id, track.partId)) {
                stale.push_back(track.id); // a freed id handed out again
                track.partId = ID();
            }
        }
    }

    std::vector<const Part*> needTrack;
    for (const Part* part : audioPartsWithoutTrack(m_score, tracks)) {
        if (std::find(newParts.begin(), newParts.end(), part) != newParts.end()) {
            needTrack.push_back(part);
        }
    }

    struct Rename {
        ArrTrackId track;
        muse::String name;
    };
    std::vector<Rename> renames;
    const std::vector<const Part*> shown = resolveAudioParts(m_score, tracks);
    for (size_t i = 0; i < tracks.size(); ++i) {
        const Part* part = shown[i];
        if (part && std::find(renamedParts.begin(), renamedParts.end(), part) != renamedParts.end()
            && tracks[i].name != part->partName()) {
            renames.push_back({ tracks[i].id, part->partName() });
        }
    }

    if (removedTracks.empty() && stale.empty() && needTrack.empty() && renames.empty()) {
        return;
    }

    struct NewTrack {
        ID partId;
        muse::String name;
    };
    std::vector<NewTrack> newTracks;
    for (const Part* part : needTrack) {
        newTracks.push_back({ part->id(), part->partName() });
    }

    // Joins the open transaction: one undo step for the score edit and the arrangement's
    m_applying = true;
    const muse::Ret ret = m_undo->edit(muse::TranslatableString("undoableAction", "Audio track"),
                                       [&removedTracks, &stale, &newTracks, &renames](IArrangement& model) -> muse::Ret {
        // The controller parks a removed track's mixer settings; undo unparks them (03a)
        for (ArrTrackId id : removedTracks) {
            if (muse::Ret r = model.removeTrack(id); !r) {
                return r;
            }
        }
        for (ArrTrackId id : stale) {
            if (muse::Ret r = model.setTrackPart(id, ID()); !r) {
                return r;
            }
        }
        for (const NewTrack& t : newTracks) {
            const muse::RetVal<ArrTrackId> added = model.addAudioTrack(t.name, -1, TimeBase::Musical);
            if (!added.ret) {
                return added.ret;
            }
            if (muse::Ret r = model.setTrackPart(added.val, t.partId); !r) {
                return r;
            }
        }
        for (const Rename& r : renames) {
            if (muse::Ret ret = model.renameTrack(r.track, r.name); !ret) {
                return ret;
            }
        }
        return muse::make_ok();
    });
    m_applying = false;
    if (!ret) {
        LOGE() << "audio parts and their tracks could not be kept in step: " << ret.toString();
    }
}

void AudioPartRule::transactionClosed(bool)
{
    m_audioPartsBefore.clear();
    m_linksBefore.clear();
    m_began = false;
}
}

#pragma once

#include <QWaylandOutputMode>
#include <QHash>
#include <QSet>
#include <functional>
#include <xf86drmMode.h>

namespace bqs {

//! Match connectors to distinct compatible CRTCs, moving flexible connectors
//! out of the way of a connector that can use only one controller.
inline QList<uint32_t> assignCrtcs(const QList<QList<uint32_t>> &candidates)
{
    QHash<uint32_t, qsizetype> owners;
    QList<uint32_t> assignment(candidates.size(), 0);
    std::function<bool(qsizetype, QSet<uint32_t> &)> assign = [&](qsizetype connector, QSet<uint32_t> &visited) {
        for (uint32_t crtc : candidates[connector]) {
            if (visited.contains(crtc))
                continue;
            visited.insert(crtc);
            if (!owners.contains(crtc) || assign(owners[crtc], visited)) {
                owners[crtc] = connector;
                assignment[connector] = crtc;
                return true;
            }
        }
        return false;
    };
    for (qsizetype i = 0; i < candidates.size(); ++i) {
        QSet<uint32_t> visited;
        assign(i, visited);
    }
    return assignment;
}

inline QWaylandOutputMode waylandMode(const drmModeModeInfo &mode)
{
    // DRM's integer vrefresh loses 59.94/59.95 Hz timings.
    double refresh = mode.htotal && mode.vtotal
            ? double(mode.clock) * 1000000.0 / (double(mode.htotal) * mode.vtotal) : mode.vrefresh * 1000.0;
    if (mode.flags & DRM_MODE_FLAG_INTERLACE)
        refresh *= 2;
    if (mode.flags & DRM_MODE_FLAG_DBLSCAN)
        refresh /= 2;
    if (mode.vscan > 1)
        refresh /= mode.vscan;
    return {{mode.hdisplay, mode.vdisplay}, qRound(refresh)};
}

} // namespace bqs

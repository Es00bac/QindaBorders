// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "geometry.h"

#include <QObject>

namespace QindaBorders {

// This machine's monitor layout, read from the QindaQt compositor's public
// org.qindaqt.Compositor1.Outputs (JSON in `ay`) and refreshed on
// OutputsChanged. Used for the Screens message and for uinput mapping; it is
// available before (and without) InputCapture consent, so this machine can
// be controlled even while its own capture is not armed.
//
// AGENT-CONTRACT: container-wm docs/wiki/reference/compositor-control-v1.md
// (Outputs: `outputs[].{enabled, geometry{x,y,width,height},
// replicationSource}`). Replicated outputs are skipped like InputCapture
// zones skip them.
class Outputs : public QObject
{
    Q_OBJECT

public:
    explicit Outputs(QObject *parent = nullptr);

    void refresh();
    const Layout &layout() const { return m_layout; }

    // Parses the Outputs JSON; exposed for tests.
    static Layout parse(const QByteArray &json);

Q_SIGNALS:
    void layoutChanged();

private Q_SLOTS:
    void onOutputsChanged();

private:
    Layout m_layout;
};

} // namespace QindaBorders

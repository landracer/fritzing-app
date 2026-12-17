/*******************************************************************

Part of the Fritzing project - http://fritzing.org
Copyright (c) 2026 Fritzing

Fritzing is free software: you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation, either version 3 of the License, or
(at your option) any later version.

Fritzing is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with Fritzing.  If not, see <http://www.gnu.org/licenses/>.

********************************************************************/

#ifndef PELINKCHIP_H
#define PELINKCHIP_H

#include <QLabel>

// ============================================================================
// The one-line per-tab link status: "3 links need placing — click to fix",
// floated over the top-right of a view's canvas, hidden when that view is clean.
//
// Why a chip and not just the dock: the dock is where linking WORKS, but a panel
// you have to think to open is a panel you do not know you need. The chip is what
// makes an incomplete part visible the moment you land on the tab, and it is the
// affordance that opens the dock — the two halves of "notice" and "act" split
// between the canvas you are looking at and the panel that does the work.
//
// Deliberately dumb: it counts, words, hides itself and reports a click. The count
// comes from PELink::problemsIn, never from anything it decides here. Its text size
// is a fixed point size in a plain child widget — it is device-space chrome and must
// never derive from the zoom (docs/design/pe-performance-guardrails.md R1: dividing a
// chrome font size by the zoom cost 51 seconds per tab switch).
// ============================================================================
class PELinkChip : public QLabel
{
    Q_OBJECT
public:
    explicit PELinkChip(QWidget * parent = nullptr);

    // 0 (or negative) hides the chip entirely: a clean view shows nothing, so the chip can never
    // become background decoration the eye learns to ignore.
    void setProblemCount(int n);
    int problemCount() const { return m_problems; }

signals:
    void clicked();

protected:
    void mousePressEvent(QMouseEvent * ev) override;

private:
    int m_problems;
};

#endif // PELINKCHIP_H

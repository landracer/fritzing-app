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

#include "pelinkchip.h"

#include <QMouseEvent>

PELinkChip::PELinkChip(QWidget * parent)
    : QLabel(parent), m_problems(0)
{
    // Fixed point size, no zoom anywhere near it (R1). It is a normal child widget, so it paints in
    // device space and costs the same at 1x as at 40x.
    setStyleSheet(QStringLiteral(
        "PELinkChip { background: palette(base); color: palette(text); border: 1px solid palette(mid);"
        " border-radius: 4px; padding: 2px 8px; }"));
    setCursor(Qt::PointingHandCursor);
    setTextInteractionFlags(Qt::NoTextInteraction);
    setVisible(false);
}

void PELinkChip::setProblemCount(int n)
{
    if (n < 0) n = 0;
    m_problems = n;
    if (m_problems == 0) { setVisible(false); return; }
    setText(m_problems == 1
                ? tr("1 link needs placing — click to fix")
                : tr("%1 links need placing — click to fix").arg(m_problems));
    setVisible(true);
    adjustSize();
    raise();
}

void PELinkChip::mousePressEvent(QMouseEvent * ev)
{
    if (ev->button() == Qt::LeftButton) {
        emit clicked();
        ev->accept();
        return;
    }
    QLabel::mousePressEvent(ev);
}

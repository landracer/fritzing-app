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

#include "pelinkpanel.h"

#include <QCheckBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMenu>
#include <QPushButton>
#include <QSettings>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace {
enum { ColConnector = 0, ColState, ColAction, ColCount };

// Row identity + the action this row offers, carried on the item, so a click never re-derives state from
// a row that may have been refreshed out from under it.
enum { RoleConnector = Qt::UserRole, RoleTerminal, RoleActionLabel, RoleNeedsAction };
} // namespace

bool PELinkPanel::dockShownByDefault()
{
    // Default true. Read, never written, here -- the shell writes it when the user actually closes the
    // dock, so that a window-wide hide (which also hides its docks) cannot be mistaken for a choice.
    return QSettings().value(QLatin1String(kDockPreferenceKey), true).toBool();
}

PELinkPanel::PELinkPanel(QWidget * parent)
    : QWidget(parent), m_problems(0)
{
    m_title = new QLabel(this);
    m_title->setStyleSheet(QStringLiteral("font-weight: bold;"));

    m_hint = new QLabel(this);
    m_hint->setObjectName(QStringLiteral("peLinkHint"));   // named so a headless test can read the wording
    m_hint->setWordWrap(true);

    m_tree = new QTreeWidget(this);
    m_tree->setObjectName(QStringLiteral("peLinkTree"));
    m_tree->setColumnCount(ColCount);
    m_tree->setHeaderLabels(QStringList() << tr("Connector") << tr("This view") << QString());
    m_tree->setRootIsDecorated(false);
    m_tree->setUniformRowHeights(true);
    m_tree->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_tree->setSelectionMode(QAbstractItemView::SingleSelection);
    m_tree->setContextMenuPolicy(Qt::CustomContextMenu);
    m_tree->header()->resizeSection(ColConnector, 130);
    m_tree->header()->resizeSection(ColState, 105);
    m_tree->header()->setStretchLastSection(true);
    connect(m_tree, SIGNAL(itemClicked(QTreeWidgetItem*,int)), this, SLOT(onRowClicked(QTreeWidgetItem*,int)));
    connect(m_tree, SIGNAL(customContextMenuRequested(QPoint)), this, SLOT(onContextMenu(QPoint)));

    m_placeAll = new QPushButton(tr("Place All Missing Here"), this);
    m_placeAll->setToolTip(tr("Draw every connector this part declares for this view and this view is "
                              "missing. Each one lands spaced out at the centre of the view."));
    m_placeAll->setEnabled(false);
    connect(m_placeAll, SIGNAL(clicked()), this, SLOT(onPlaceAll()));

    m_terminalMode = new QCheckBox(tr("Terminal Mode (drag anchors)"), this);
    m_terminalMode->setToolTip(tr("Show the draggable anchor handles in this view, labelled with the "
                                  "connector each one belongs to."));
    connect(m_terminalMode, SIGNAL(toggled(bool)), this, SIGNAL(terminalModeToggled(bool)));

    auto * buttons = new QHBoxLayout;
    buttons->addWidget(m_placeAll);
    buttons->addStretch();
    buttons->addWidget(m_terminalMode);

    auto * lay = new QVBoxLayout(this);
    lay->setContentsMargins(8, 8, 8, 8);
    lay->addWidget(m_title);
    lay->addWidget(m_hint);
    lay->addWidget(m_tree, 1);
    lay->addLayout(buttons);
}

void PELinkPanel::setView(const QString & viewXmlName, const QString & displayName)
{
    m_view = viewXmlName;
    m_title->setText(tr("%1 links").arg(displayName));
}

int PELinkPanel::refresh(const QDomElement & fzpRoot, const QDomDocument & viewDoc)
{
    // Keep the user's place: this runs after every placement and every tab switch, and a list that jumps
    // back to the top mid-job on a 24-pin part is unusable.
    const QString keepId = m_tree->currentItem()
                               ? m_tree->currentItem()->data(ColConnector, RoleConnector).toString()
                               : QString();

    m_tree->clear();
    m_problems = 0;

    // build() is whole-part by design (a link spans views); this panel shows one column of it. Reusing it
    // instead of writing a per-view reader is what makes it impossible for this table and the Links tab to
    // disagree about what is broken.
    QMap<QString, QDomDocument> docs;
    if (!m_view.isEmpty()) docs.insert(m_view, viewDoc);
    const QList<PELink::Row> rows = PELink::build(fzpRoot, docs);

    QTreeWidgetItem * reselect = nullptr;
    for (const PELink::Row & row : rows) {
        const PELink::Cell * cell = nullptr;
        for (const PELink::Cell & c : row.cells) {
            if (c.view == m_view) { cell = &c; break; }
        }
        if (cell == nullptr) continue;

        auto * item = new QTreeWidgetItem(m_tree);
        item->setText(ColConnector, row.name == row.connectorId
                                        ? row.connectorId
                                        : QStringLiteral("%1 (%2)").arg(row.name, row.connectorId));
        item->setText(ColState, cell->describe());
        item->setData(ColConnector, RoleConnector, row.connectorId);
        item->setData(ColConnector, RoleTerminal, cell->terminalId);
        item->setData(ColConnector, RoleActionLabel, PELink::actionLabel(*cell));
        item->setData(ColConnector, RoleNeedsAction, cell->needsAction());

        if (cell->needsAction()) {
            ++m_problems;
            // The state is in the TEXT; colour is emphasis only, so the row still reads correctly in a
            // theme that ignores custom foregrounds.
            item->setForeground(ColState, QBrush(QColor(Qt::darkRed)));
            const QString label = PELink::actionLabel(*cell);
            auto * btn = new QPushButton(label, m_tree);
            btn->setProperty("connectorId", row.connectorId);
            btn->setProperty("baseLabel", label);
            btn->setProperty("terminalId", cell->terminalId);
            connect(btn, SIGNAL(clicked()), this, SLOT(onPlaceRow()));
            m_tree->setItemWidget(item, ColAction, btn);
        }
        else if (cell->state == PELink::NotInView) {
            // Left visible on purpose: "why isn't connector 5 here?" is otherwise unanswerable, and the
            // honest answer is that this part does not put it in this view.
            item->setForeground(ColState, QBrush(QColor(Qt::gray)));
        }
        if (!keepId.isEmpty() && row.connectorId == keepId) reselect = item;
    }

    if (reselect) m_tree->setCurrentItem(reselect);
    m_placeAll->setEnabled(m_problems > 0);
    setArmedConnector(m_armed);
    reportState(rows.isEmpty());
    return m_problems;
}

void PELinkPanel::reportState(bool noConnectors)
{
    if (m_view.isEmpty()) { setHint(tr("This tab does not carry connectors."), false); return; }
    if (noConnectors)     { setHint(tr("This part declares no connectors yet."), false); return; }
    if (m_problems == 0)  { setHint(tr("Every connector in this view is linked."), false); return; }
    setHint(tr("%1 connector%2 in this view %3 not drawn yet. Press \"%4\" on its row, then click where "
               "the pin belongs in the canvas. Escape cancels.")
                .arg(m_problems)
                .arg(m_problems == 1 ? QString() : QStringLiteral("s"))
                .arg(m_problems == 1 ? QStringLiteral("is") : QStringLiteral("are"))
                .arg(tr("Place pin here")),
            true);
}

void PELinkPanel::setArmedConnector(const QString & cid)
{
    m_armed = cid;
    // Say WHICH row is waiting for the click. A crosscursor alone is easy to miss, and a button that
    // still reads "Place pin here" after you have armed it reads like the press did nothing.
    for (int i = 0; i < m_tree->topLevelItemCount(); ++i) {
        QTreeWidgetItem * item = m_tree->topLevelItem(i);
        if (item == nullptr) continue;
        auto * btn = qobject_cast<QPushButton *>(m_tree->itemWidget(item, ColAction));
        if (btn == nullptr) continue;
        const bool armed = (!cid.isEmpty() && btn->property("connectorId").toString() == cid);
        btn->setText(armed ? tr("Click the canvas…") : btn->property("baseLabel").toString());
    }
}

void PELinkPanel::selectConnector(const QString & cid)
{
    if (QTreeWidgetItem * item = rowFor(cid)) m_tree->setCurrentItem(item);
}

void PELinkPanel::setTerminalModeChecked(bool on)
{
    if (m_terminalMode) m_terminalMode->setChecked(on);
}

bool PELinkPanel::terminalModeChecked() const
{
    return m_terminalMode ? m_terminalMode->isChecked() : false;
}

QTreeWidgetItem * PELinkPanel::rowFor(const QString & connectorId) const
{
    for (int i = 0; i < m_tree->topLevelItemCount(); ++i) {
        QTreeWidgetItem * item = m_tree->topLevelItem(i);
        if (item && item->data(ColConnector, RoleConnector).toString() == connectorId) return item;
    }
    return nullptr;
}

bool PELinkPanel::rowOf(QTreeWidgetItem * item, RowData * out) const
{
    if (item == nullptr || out == nullptr) return false;
    out->connectorId = item->data(ColConnector, RoleConnector).toString();
    out->terminalId  = item->data(ColConnector, RoleTerminal).toString();
    out->actionLabel = item->data(ColConnector, RoleActionLabel).toString();
    out->needsAction = item->data(ColConnector, RoleNeedsAction).toBool();
    return !out->connectorId.isEmpty();
}

void PELinkPanel::onRowClicked(QTreeWidgetItem * item, int column)
{
    RowData d;
    if (!rowOf(item, &d)) return;
    // Clicking a row shows you THAT connector on the canvas: the two-way sync the old PE had, and the
    // reason the panel and the canvas cannot drift out of step.
    emit connectorHighlighted(d.connectorId);
    if (column == ColAction && d.needsAction) emit placeRequested(d.connectorId, d.terminalId);
}

void PELinkPanel::onPlaceRow()
{
    auto * btn = qobject_cast<QPushButton *>(sender());
    if (btn == nullptr) return;
    const QString cid = btn->property("connectorId").toString();
    if (cid.isEmpty()) return;
    emit placeRequested(cid, btn->property("terminalId").toString());
}

void PELinkPanel::onPlaceAll()
{
    emit placeAllRequested();
}

void PELinkPanel::onContextMenu(const QPoint & pos)
{
    RowData d;
    if (!rowOf(m_tree->itemAt(pos), &d)) return;
    QMenu menu(this);
    QAction * hl  = menu.addAction(tr("Highlight on canvas"));
    QAction * clr = menu.addAction(tr("Clear anchor here"));
    clr->setEnabled(!d.terminalId.isEmpty());
    clr->setToolTip(tr("Remove this view's anchor so the link has to be placed again."));
    QAction * chosen = menu.exec(m_tree->viewport()->mapToGlobal(pos));
    if (chosen == hl) emit connectorHighlighted(d.connectorId);
    else if (chosen == clr) emit clearAnchorRequested(d.connectorId);
}

void PELinkPanel::setHint(const QString & text, bool problems)
{
    m_hint->setText(text);
    // Colour is emphasis only -- the text always says what is wrong.
    m_hint->setStyleSheet(problems ? QStringLiteral("color: palette(bright-text);") : QString());
}



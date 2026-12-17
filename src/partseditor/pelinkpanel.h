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

#ifndef PELINKPANEL_H
#define PELINKPANEL_H

#include <QDomDocument>
#include <QString>
#include <QWidget>

#include "pelinkstatus.h"

class QCheckBox;
class QLabel;
class QPushButton;
class QTreeWidget;
class QTreeWidgetItem;

// ============================================================================
// The PER-VIEW connector linker: the panel that sits beside a view's canvas and
// lets you tie that view's pins out, one click at a time, while looking at it.
//
// Why this exists next to (not instead of) the whole-part Links tab: the tab is a
// verification table -- read the part, find what is broken, fix it in bulk. That is
// the wrong shape for authoring. Building a part you work one view at a time, and the
// batch button dropped every new pin on the viewBox centre for you to drag in later,
// which is two jobs where the old PE asked for one. Here: pick a connector, click the
// canvas, the pin is where you pointed.
//
// The panel retargets to whichever view tab is active (the shell calls setView), so
// one instance serves breadboard, schematic and PCB without three copies of the state.
//
// Every decision -- what is missing, what a row offers, how big a pin is -- comes from
// PELink (pure QDom, golden-tested). This widget renders rows and forwards clicks. That
// split is deliberate: PEMainWindow cannot be linked into test_pesvgeditor (AGENTS §5
// note 8), so nothing with a decision in it may live in a widget.
// ============================================================================
class PELinkPanel : public QWidget
{
    Q_OBJECT
public:
    explicit PELinkPanel(QWidget * parent = nullptr);

    // Whether the linker dock starts visible. ON by default (user report, 2026-12-16: "I had to toggle
    // linker in view -- set those on by default"): this panel is the only place the link state of the view
    // in front of you is actionable, so a panel that ships hidden makes the first action a hunt through the
    // View menu. A deliberate hide is remembered by the shell, so this is not nagging.
    static constexpr const char * kDockPreferenceKey = "partsEditorShowConnectorLinker";
    static bool dockShownByDefault();

    // Which view this panel is acting on. Called by the shell on tab switch.
    void setView(const QString & viewXmlName, const QString & displayName);
    QString viewXmlName() const { return m_view; }

    // Re-read this view's rows. Returns the number of cells needing action IN THIS VIEW, which is what
    // the shell puts on the tab's status chip.
    int refresh(const QDomElement & fzpRoot, const QDomDocument & viewDoc);

    // Reflect the editor's armed placement on the row (the shell relays beginPlaceConnector). Passing
    // "" clears every row, so a cancelled or escaped placement cannot leave a live-looking button.
    void setArmedConnector(const QString & cid);
    // Canvas -> panel: select connectorId's row without re-emitting connectorHighlighted (no echo).
    void selectConnector(const QString & cid);
    // Seed the Terminal Mode box from the editor's real state (the shell does this on retarget). Blocked
    // signals by the caller: seeding must not look like an edit or it toggles every view.
    void setTerminalModeChecked(bool on);
    bool terminalModeChecked() const;

signals:
    // "Place this connector" -- the shell arms the active editor, whose next canvas click writes it.
    // terminalId is the anchor this view declares ("" when it declares none), so the shell does not have
    // to re-read the fzp to know whether the click must also anchor.
    void placeRequested(const QString & connectorId, const QString & terminalId);
    void placeAllRequested();                       // everything missing in THIS view
    void clearAnchorRequested(const QString & connectorId);
    void terminalModeToggled(bool on);
    void connectorHighlighted(const QString & connectorId);

private slots:
    void onRowClicked(QTreeWidgetItem * item, int column);
    void onPlaceRow();          // a row's own "Place" button -- arms that one connector
    void onPlaceAll();          // the batch button -- everything missing in this view
    void onContextMenu(const QPoint & pos);

private:
    struct RowData { QString connectorId, terminalId, actionLabel; bool needsAction; };

    void setHint(const QString & text, bool problems);
    // The one-line summary under the title. Split out of refresh() so the wording is one place.
    void reportState(bool noConnectors);
    QTreeWidgetItem * rowFor(const QString & connectorId) const;
    bool rowOf(QTreeWidgetItem * item, RowData * out) const;

    QString m_view;
    QTreeWidget * m_tree;
    QLabel * m_hint;
    QLabel * m_title;
    QPushButton * m_placeAll;
    QCheckBox * m_terminalMode;
    QString m_armed;
    int m_problems;
};

#endif // PELINKPANEL_H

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

#ifndef PELINKWIDGET_H
#define PELINKWIDGET_H

#include <QDomDocument>
#include <QMap>
#include <QWidget>

#include "pelinkstatus.h"

class QLabel;
class QPushButton;
class QTreeWidget;
class QTreeWidgetItem;

// ============================================================================
// The connector LINK dashboard: the surface the old parts editor had and this
// one did not -- a per-connector, per-view readout of whether the schematic pin
// and the pcb pad are actually the SAME connector, and a way to create what is
// missing when building a part from scratch.
//
// docs/design/pe-engine-rewrite.md 6b(3). All state and every write lives in
// PELink (pure QDom, golden-tested headlessly); this widget only renders rows
// and forwards clicks. That split is deliberate: PEMainWindow cannot be linked
// into test_pesvgeditor (AGENTS §5 note 8), so anything with a decision in it
// must not live in a widget.
// ============================================================================
class PELinkWidget : public QWidget
{
	Q_OBJECT
public:
	explicit PELinkWidget(QWidget * parent = nullptr);

	// Re-read the table from the model. Returns the number of cells that need action, so the shell can
	// put it in a status message without re-deriving it.
	int refresh(const QDomElement & fzpRoot, const QMap<QString, QDomDocument> & viewDocs);

	QString currentConnectorId() const;               // "" when nothing selected
	void setRealizeEnabled(bool enabled);

public slots:
	// Reflect a report from PELink::realizeAll() in the summary line (the shell does the write, the
	// widget only words it) and refresh afterwards.
	void showRealizeReport(const PELink::RealizeReport & report);

signals:
	void realizeRequested();                          // "create the missing graphics"
	void connectorSelected(const QString & connectorId);

private slots:
	void onSelectionChanged();

private:
	void setSummary(const QString & text, bool problems);

	QTreeWidget * m_tree;
	QLabel * m_summary;
	QPushButton * m_realize;
	int m_problems;
};

#endif // PELINKWIDGET_H
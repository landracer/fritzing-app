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

#include "pelinkwidget.h"

#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace {
// Column order mirrors PELink::linkableViews(); the icon view never carries a connector.
enum { ColConnector = 0, ColName, ColBreadboard, ColSchematic, ColPcb, ColCount };

// The view column for a view xml name, or -1 (the icon view has no column).
int columnForView(const QString & viewXmlName)
{
	if (viewXmlName == QLatin1String("breadboardView")) return ColBreadboard;
	if (viewXmlName == QLatin1String("schematicView"))  return ColSchematic;
	if (viewXmlName == QLatin1String("pcbView"))        return ColPcb;
	return -1;
}
} // namespace

PELinkWidget::PELinkWidget(QWidget * parent)
	: QWidget(parent), m_tree(nullptr), m_summary(nullptr), m_realize(nullptr), m_problems(0)
{
	m_tree = new QTreeWidget(this);
	m_tree->setColumnCount(ColCount);
	m_tree->setHeaderLabels(QStringList()
		<< tr("Connector") << tr("Name") << tr("Breadboard") << tr("Schematic") << tr("PCB"));
	m_tree->setRootIsDecorated(false);
	m_tree->setUniformRowHeights(true);
	m_tree->setSelectionBehavior(QAbstractItemView::SelectRows);
	m_tree->setSelectionMode(QAbstractItemView::SingleSelection);
	m_tree->header()->setStretchLastSection(true);
	m_tree->header()->resizeSection(ColConnector, 110);
	m_tree->header()->resizeSection(ColName, 120);
	connect(m_tree, SIGNAL(itemSelectionChanged()), this, SLOT(onSelectionChanged()));

	m_summary = new QLabel(this);
	m_summary->setWordWrap(true);
	m_summary->setTextInteractionFlags(Qt::TextSelectableByMouse);

	m_realize = new QPushButton(tr("Create Missing Graphics"), this);
	m_realize->setToolTip(tr("Draw every connector graphic and terminal that the part declares "
	                         "but that no view contains yet, then anchor each terminal to its pin."));
	m_realize->setEnabled(false);
	connect(m_realize, SIGNAL(clicked()), this, SIGNAL(realizeRequested()));

	auto * buttons = new QHBoxLayout;
	buttons->addWidget(m_realize);
	buttons->addStretch();

	auto * lay = new QVBoxLayout(this);
	lay->setContentsMargins(6, 6, 6, 6);
	lay->addWidget(m_summary);
	lay->addLayout(buttons);
	lay->addWidget(m_tree, 1);
}

int PELinkWidget::refresh(const QDomElement & fzpRoot, const QMap<QString, QDomDocument> & viewDocs)
{
	// Preserve the user's place: this runs on every edit and every tab switch, and a dashboard that
	// jumps back to the top each time is unusable while working on pin 7 of 24.
	const QString keepId = currentConnectorId();

	m_tree->clear();
	m_problems = 0;

	const QList<PELink::Row> rows = PELink::build(fzpRoot, viewDocs);
	QTreeWidgetItem * reselect = nullptr;
	for (const PELink::Row & row : rows) {
		auto * item = new QTreeWidgetItem(m_tree);
		item->setText(ColConnector, row.connectorId);
		item->setText(ColName, row.name);
		item->setData(ColConnector, Qt::UserRole, row.connectorId);

		for (const PELink::Cell & c : row.cells) {
			const int col = columnForView(c.view);
			if (col < 0) continue;
			item->setText(col, c.describe());
			if (c.needsAction()) {
				++m_problems;
				// State is carried in the TEXT; colour is only emphasis, so the table still reads
				// correctly in a theme that ignores custom colours.
				item->setForeground(col, QBrush(QColor(Qt::darkRed)));
			}
		}
		if (!row.linked()) item->setToolTip(ColConnector, row.problems().join(QLatin1Char('\n')));
		if (!keepId.isEmpty() && row.connectorId == keepId) reselect = item;
	}

	if (reselect) m_tree->setCurrentItem(reselect);

	if (m_problems == 0) {
		setSummary(rows.isEmpty() ? tr("This part declares no connectors.")
		                          : tr("All %1 connector%2 are linked across every view they appear in.")
		                                .arg(rows.size())
		                                .arg(rows.size() == 1 ? QString() : QStringLiteral("s")),
		             false);
	}
	else {
		setSummary(tr("%1 link%2 need%3 attention. Select a row, then use \"%4\" to draw what is "
		              "missing (a new pin appears at the centre of the view for you to drag into place).")
		              .arg(m_problems)
		              .arg(m_problems == 1 ? QString() : QStringLiteral("s"))
		              .arg(m_problems == 1 ? QStringLiteral("s") : QString())
		              .arg(m_realize->text()),
		         true);
	}
	m_realize->setEnabled(m_problems > 0);
	return m_problems;
}

void PELinkWidget::showRealizeReport(const PELink::RealizeReport & report)
{
	if (!report.failures.isEmpty()) {
		setSummary(tr("%1. %2 could not be created: %3")
		              .arg(report.summary(), QString::number(report.failures.size()),
		                   report.failures.join(QStringLiteral("; "))),
		         true);
		return;
	}
	setSummary(tr("%1. New pins are placed at the centre of each view -- switch on Terminal Mode to "
	              "drag them onto their pads."),
	         false);
}

void PELinkWidget::setRealizeEnabled(bool enabled)
{
	if (m_realize) m_realize->setEnabled(enabled && m_problems > 0);
}

QString PELinkWidget::currentConnectorId() const
{
	QTreeWidgetItem * item = m_tree->currentItem();
	if (item == nullptr) return QString();
	return item->data(ColConnector, Qt::UserRole).toString();
}

void PELinkWidget::onSelectionChanged()
{
	const QString cid = currentConnectorId();
	if (!cid.isEmpty()) emit connectorSelected(cid);
}

void PELinkWidget::setSummary(const QString & text, bool problems)
{
	m_summary->setText(text);
	// Colour alone must never be the signal -- the text always says what is wrong; this is emphasis only.
	m_summary->setStyleSheet(problems ? QStringLiteral("color: palette(bright-text);") : QString());
}
// Standalone SVG part editor (docs/design/pe-selfpaint-renderer.md; Slice F: save).
//
// Deliberately shares NOTHING with src/partseditor/pemainwindow.cpp or the Fritzing part-load
// pipeline (ReferenceModel / PartBase / ModelItemManager). It opens a part the way a user does --
// from a .fzp -- by resolving the fzp's <pcbView>/<breadboardView>/<schematicView><layers image=...>
// to its RAW svg and handing it to PESvgEditor, which draws it through the sole-renderer itemization
// (PEItemPlan): a group that contains editable id'd primitives is descended so each pad/pin is its own
// selectable item; a group of opaque (id-less/deferred) art is rendered whole as one non-selectable item.
// No element is painted twice.
//
// RAW-SOURCE-OF-TRUTH (why this reads cleanly and Save is safe): library svgs already author each layer's
// colour per layer-group (e.g. copper is authored fill/stroke #f7bd13). The editor therefore loads the svg
// in its raw on-disk bytes -- no load-time recolouring -- and selects which layers to show via
// PESvgEditor::setVisibleLayers. So editing mutates the real geometry and Save (File > Save / Save As) writes
// those exact bytes back: geometry edits persist faithfully, and view colours never leak into the file. No
// ItemBase, no ConnectorItem, no PE reload path in this render chain at all.
#include <QApplication>
#include <QMainWindow>
#include <QMenuBar>
#include <QAction>
#include <QActionGroup>
#include <QFileDialog>
#include <QDomDocument>
#include <QFile>
#include <QFileInfo>
#include <QDir>
#include <QStatusBar>
#include <QTimer>
#include <QMessageBox>
#include <QCloseEvent>
#include <QGraphicsView>
#include <QDebug>
#include <QWidget>
#include <QLineEdit>
#include <QDoubleSpinBox>
#include <QFontComboBox>
#include <QLabel>
#include <QHBoxLayout>
#include "pesvgeditor.h"
#include "pesvgpartloader.h"
#include "peunits.h"
#include <QGraphicsScene>
#include <QGraphicsItem>
#include <QFile>
#include <cstdio>

class EditorWindow : public QMainWindow {
public:
    // R3 visual-capture hook (headless; used with PED_SHOT). Drives a press -> move pair through the
    // controller so an alignment guide is live when the screenshot is taken, and deliberately leaves the
    // drag OPEN (no release): a guide must not outlive its drag, so the only moment a guide is visible is
    // mid-drag. It goes through the same handlePress/handleMove the mouse path uses -- not a drawing
    // shortcut -- so the PNG shows the real snap state. Spec is "dx,dy:dx,dy"; the offsets are what matter
    // (see driveDrag), and they are SCENE units, where a typical pad is a few units and the snap grab is
    // kSnapPx / view-scale (order 0.3 units at a pcb fit-zoom).
    static QPointF parsePoint(const QString & s)
    {
        const QStringList xy = s.split(',', Qt::SkipEmptyParts);
        if (xy.count() != 2) return QPointF();
        return QPointF(xy.at(0).toDouble(), xy.at(1).toDouble());
    }

    void driveDrag(const QString & spec)
    {
        const QStringList halves = spec.split(':', Qt::SkipEmptyParts);
        if (halves.count() != 2) return;
        const QPointF p = parsePoint(halves.at(0));
        const QPointF m = parsePoint(halves.at(1));
        if (p.isNull() && m.isNull()) return;
        // Anchor the offset to a real piece of geometry so one capture spec works across parts; falls back
        // to the raw spec when the scene is empty.
        QPointF base = p, dest = m;
        if (auto * scene = m_editor->findChild<QGraphicsScene *>()) {
            for (QGraphicsItem * it : scene->items()) {
                if (!(it->flags() & QGraphicsItem::ItemIsSelectable)) continue;
                // Grab the CENTRE of the first selectable item: hit-testing is shape-based, so the
                // item's origin is often outside its own geometry (a pad's bounding box is offset from
                // its centre), and pressing there selects nothing and the capture silently shows nothing.
                base = it->mapToScene(it->boundingRect().center());
                dest = base + (m - p);
                break;
            }
        }
        m_editor->handlePress(base);
        m_editor->handleMove(dest);

    }

    // Headless selection probe: press at an EXACT scene point (bypassing driveDrag's first-item anchor)
    // and report which element the editor selected. Lets a square/outline-vs-interior-pick be proven on a
    // real part svg from the CLI. PED_SELECT="x,y[,x,y...]" runs each press in turn (releasing between),
    // printing "SELECTED <id-or-EMPTY>" per point so a shell check can assert square-selectable / interior-
    // picks-pad behaviour without a human at the mouse. Goes through the real handlePress/handleRelease.
    void probeSelection(const QString & spec)
    {
        for (const QString & half : spec.split(':', Qt::SkipEmptyParts)) {
            const QPointF p = parsePoint(half);
            m_editor->handlePress(p);
            const QString id = m_editor->selectedId();
            printf("SELECTED %s @ (%.3f,%.3f)\n", id.isEmpty() ? "EMPTY" : qPrintable(id), p.x(), p.y());
            fflush(stdout);
            m_editor->handleRelease(p);
        }
    }

    EditorWindow() {
        m_editor = new PESvgEditor(this);
        setCentralWidget(m_editor);
        statusBar()->showMessage(tr("Open a part (.fzp) to begin."));

        auto * mFile = menuBar()->addMenu(tr("&File"));

        auto * openPartAct = new QAction(tr("&Open Part (.fzp)..."), this);
        openPartAct->setShortcut(QKeySequence::Open);
        connect(openPartAct, &QAction::triggered, this, [this]() { openPartDialog(); });
        mFile->addAction(openPartAct);

        auto * openSvgAct = new QAction(tr("Open Raw &SVG..."), this);
        connect(openSvgAct, &QAction::triggered, this, [this]() { openSvgDialog(); });
        mFile->addAction(openSvgAct);

        mFile->addSeparator();

        // Slice F: persist edits. Save writes the edited DOM back to the file the part/svg was opened from
        // (raw on-disk bytes, so geometry persists and no view colour leaks in). Save As lets the user pick a
        // new path. Both drive PESvgEditor::saveToPath, which clears dirty on success.
        auto * saveAct = new QAction(tr("&Save"), this);
        saveAct->setShortcut(QKeySequence::Save);
        connect(saveAct, &QAction::triggered, this, [this]() {
            if (saveDocument(m_editor->currentFilepath()))
                statusBar()->showMessage(tr("Saved %1").arg(m_editor->currentFilepath()));
        });
        mFile->addAction(saveAct);

        auto * saveAsAct = new QAction(tr("Save &As..."), this);
        saveAsAct->setShortcut(QKeySequence::SaveAs);
        connect(saveAsAct, &QAction::triggered, this, [this]() {
            const QString start = m_editor->currentFilepath().isEmpty() ? m_svgDirRoot : m_editor->currentFilepath();
            const QString path = QFileDialog::getSaveFileName(this, tr("Save SVG"), start, tr("SVG files (*.svg)"));
            if (!path.isEmpty() && saveDocument(path))
                statusBar()->showMessage(tr("Saved %1").arg(path));
        });
        mFile->addAction(saveAsAct);

        mFile->addSeparator();
        auto * quitAct = new QAction(tr("&Quit"), this);
        connect(quitAct, &QAction::triggered, this, &QMainWindow::close);
        mFile->addAction(quitAct);

        auto * mView = menuBar()->addMenu(tr("&View"));

        auto * viewGroup = new QActionGroup(this);
        viewGroup->setExclusive(true);

        struct ViewDef { const char * name; PESvgPartLoader::View v; } views[] = {
            { "PCB",        PESvgPartLoader::PcbView },
            { "Breadboard", PESvgPartLoader::BreadboardView },
            { "Schematic",  PESvgPartLoader::SchematicView },
            // The app's Parts Editor gives the icon its own tab; the tool must be able to open it too,
            // otherwise an icon rendering report can only be described, never reproduced here.
            { "Icon",       PESvgPartLoader::IconView },
        };
        for (auto & vd : views) {
            auto * a = new QAction(tr(vd.name), this);
            a->setCheckable(true);
            a->setData(static_cast<int>(vd.v));
            viewGroup->addAction(a);
            mView->addAction(a);
            if (vd.v == PESvgPartLoader::PcbView) a->setChecked(true);
        }
        connect(viewGroup, &QActionGroup::triggered, this, [this](QAction * a) {
            m_activeView = static_cast<PESvgPartLoader::View>(a->data().toInt());
            if (!m_currentFzp.isEmpty()) loadFzp(m_currentFzp, m_activeView);
        });

        // --- R4: zoom. Without this the tool could only ever show the fitted view, which is
        // exactly the state that made the grid look broken (a 10-mil lattice is ~2 screen px on a
        // fitted PCB part) and made small views such as a schematic look unrendered. Wheel zooms at
        // the cursor; these items are the no-cursor equivalent.
        mView->addSeparator();
        auto * zIn = mView->addAction(tr("Zoom &In"), this, [this] { zoomBy(1.25); });
        zIn->setShortcut(QKeySequence::ZoomIn);
        auto * zOut = mView->addAction(tr("Zoom &Out"), this, [this] { zoomBy(1.0 / 1.25); });
        zOut->setShortcut(QKeySequence::ZoomOut);
        auto * zFit = mView->addAction(tr("&Fit to Window"), this, [this] {
            m_editor->fitToWindow();
            updateZoomTitle();
        });
        zFit->setShortcut(QKeySequence(tr("Ctrl+0")));
        mView->addAction(tr("Actual Size (100%)"), this, [this] {
            m_editor->zoomActualSize();
            updateZoomTitle();
        });

        // --- Edit menu: undo / redo of element moves --------------------------------------
        auto * mEdit = menuBar()->addMenu(tr("&Edit"));
        m_undoAct = new QAction(tr("&Undo Move"), this);
        m_undoAct->setShortcut(QKeySequence::Undo);
        m_undoAct->setEnabled(false);
        connect(m_undoAct, &QAction::triggered, m_editor, &PESvgEditor::undo);
        mEdit->addAction(m_undoAct);

        m_redoAct = new QAction(tr("&Redo Move"), this);
        m_redoAct->setShortcut(QKeySequence::Redo);
        m_redoAct->setEnabled(false);
        connect(m_redoAct, &QAction::triggered, m_editor, &PESvgEditor::redo);
        mEdit->addAction(m_redoAct);

        // R2: the readout unit selector (px / in / mm / mil). Choosing one pushes it into the editor,
        // which persists the preference and re-formats the live selection readout.
        auto * unitsGroup = new QActionGroup(this);
        unitsGroup->setExclusive(true);
        for (const QString & u : PEUnits::availableUnits()) {
            auto * a = new QAction(u, this);
            a->setCheckable(true);
            a->setData(u);
            if (u == m_editor->units()) a->setChecked(true);
            unitsGroup->addAction(a);
            mView->addAction(a);
        }
        connect(unitsGroup, &QActionGroup::triggered, this, [this](QAction * a) {
            m_editor->setUnits(a->data().toString());
        });

        // M2/M3: toggle the on-canvas measurement chrome (rulers + origin + live dimension labels).
        auto * rulerAct = new QAction(tr("Show &Rulers"), this);
        rulerAct->setCheckable(true);
        rulerAct->setChecked(m_editor->rulersVisible());
        connect(rulerAct, &QAction::toggled, this, [this](bool on) { m_editor->setRulersVisible(on); });
        connect(m_editor, &PESvgEditor::rulersChanged, rulerAct, &QAction::setChecked);
        mView->addSeparator();
        mView->addAction(rulerAct);

        // Selection readout + dirty/undo state drive the status bar and Edit menu.
        connect(m_editor, &PESvgEditor::selectionInfo, this, [this](const QString & text) {
            if (!text.isEmpty()) statusBar()->showMessage(tr("Selected: %1").arg(text));
        });
        // R2: the cursor position, in the current unit. A hover is not a selection, so it is shown as-is.
        connect(m_editor, &PESvgEditor::cursorMoved, this, [this](const QPointF &, const QString & formatted) {
            statusBar()->showMessage(tr("Cursor: %1").arg(formatted));
        });
        connect(m_editor, &PESvgEditor::unitsChanged, this, [this](const QString & unit) {
            statusBar()->showMessage(tr("Units: %1").arg(unit));
        });
        connect(m_editor, &PESvgEditor::undoRedoChanged, this, [this]() {
            m_undoAct->setEnabled(m_editor->canUndo());
            m_redoAct->setEnabled(m_editor->canRedo());
        });
        connect(m_editor, &PESvgEditor::dirtyChanged, this, [this](bool dirty) {
            m_dirty = dirty;
            updateTitle();
        });

        // Text/label editing chrome. A placed <text> must be fully editable (content, size, face), so the
        // tool mirrors the app's status-bar group: shown only when a <text> is selected, writing back
        // through the same undoable DOM path (PESvgEditor::setSelectedText/FontSize/FontFamily).
        m_textGroup = new QWidget(this);
        {
            QHBoxLayout * lay = new QHBoxLayout(m_textGroup);
            lay->setContentsMargins(0, 0, 0, 0);
            lay->setSpacing(4);
            m_textContent = new QLineEdit(m_textGroup);
            m_textContent->setPlaceholderText(tr("label text"));
            m_textContent->setFixedWidth(140);
            lay->addWidget(new QLabel(tr("text:"), m_textGroup));
            lay->addWidget(m_textContent);
            m_fontSizeSpin = new QDoubleSpinBox(m_textGroup);
            m_fontSizeSpin->setRange(0.1, 10000.0);
            m_fontSizeSpin->setDecimals(2);
            m_fontSizeSpin->setSingleStep(0.5);
            m_fontSizeSpin->setPrefix(tr("size: "));
            lay->addWidget(m_fontSizeSpin);
            m_fontFamily = new QFontComboBox(m_textGroup);
            m_fontFamily->setEditable(true);
            m_fontFamily->setFixedWidth(140);
            lay->addWidget(m_fontFamily);
        }
        m_textGroup->setVisible(false);
        statusBar()->addPermanentWidget(m_textGroup);
        connect(m_textContent, &QLineEdit::editingFinished, this, [this] {
            m_editor->setSelectedText(m_textContent->text());
        });
        // Commit on editingFinished (Enter/focus-out), NOT valueChanged: the spin's valueChanged also fires
        // while we SEED it on selection, which would mark the document dirty (and push an undo step) merely
        // by clicking a label. Same reasoning as the app shell.
        connect(m_fontSizeSpin, &QDoubleSpinBox::editingFinished, this, [this] {
            m_editor->setSelectedFontSize(m_fontSizeSpin->value());
        });
        connect(m_fontFamily, &QFontComboBox::activated, this, [this](int) {
            m_editor->setSelectedFontFamily(m_fontFamily->currentFont().family());
        });
        connect(m_editor, &PESvgEditor::elementSelected, this, [this](const QString & id) {
            const bool isText = !id.isEmpty() && m_editor->selectedKind() == QLatin1String("text");
            m_textGroup->setVisible(isText);
            if (!isText) return;
            const QSignalBlocker bc(m_textContent), bs(m_fontSizeSpin), bf(m_fontFamily);
            m_textContent->setText(m_editor->selectedText());
            const double fs = m_editor->selectedFontSize();
            m_fontSizeSpin->setValue(fs > 0.0 ? fs : 8.0);
            if (!m_editor->selectedFontFamily().isEmpty())
                m_fontFamily->setCurrentFont(QFont(m_editor->selectedFontFamily()));
        });

        // Measurement M1: numeric X/Y/W/H entry, mirroring the app shell so the standalone tool (and a
        // PED_SHOT capture) exercises the identical write path (PESvgEditor::setSelectedBox).
        m_posGroup = new QWidget(this);
        {
            QHBoxLayout * lay = new QHBoxLayout(m_posGroup);
            lay->setContentsMargins(0, 0, 0, 0);
            lay->setSpacing(3);
            static const char * const kLabels[4] = { "X", "Y", "W", "H" };
            for (int i = 0; i < 4; ++i) {
                auto * sp = new QDoubleSpinBox(m_posGroup);
                sp->setRange(i < 2 ? -100000.0 : 0.0, 100000.0);
                sp->setDecimals(3);
                sp->setButtonSymbols(QAbstractSpinBox::NoButtons);
                sp->setFixedWidth(78);
                sp->setPrefix(QString::fromLatin1("%1:").arg(QLatin1String(kLabels[i])));
                lay->addWidget(sp);
                m_posSpin[i] = sp;
                const int axis = i;
                connect(sp, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, [this, axis](double v) {
                    if (m_editor->selectedId().isEmpty()) return;
                    const double px = PEUnits::unitsToPx(v, m_editor->units());
                    QRectF cur = m_editor->selectedBox();
                    if (cur.isNull()) return;
                    switch (axis) {
                        case 0: cur.moveTopLeft(QPointF(px, cur.top())); break;
                        case 1: cur.moveTopLeft(QPointF(cur.left(), px)); break;
                        case 2: cur.setWidth(px); break;
                        case 3: cur.setHeight(px); break;
                    }
                    m_editor->setSelectedBox(cur, axis >= 2);
                });
            }
            m_posGroup->setVisible(false);
            statusBar()->addPermanentWidget(m_posGroup);
        }
        auto seedPosFields = [this] {
            if (m_editor->selectedId().isEmpty()) { m_posGroup->setVisible(false); return; }
            const QRectF b = m_editor->selectedBox();
            if (b.isNull()) { m_posGroup->setVisible(false); return; }
            const bool resizable = m_editor->selectionResizable();
            const QString unit = m_editor->units();
            const QSignalBlocker b0(m_posSpin[0]), b1(m_posSpin[1]), b2(m_posSpin[2]), b3(m_posSpin[3]);
            m_posSpin[0]->setValue(PEUnits::pxToUnits(b.x(), unit));
            m_posSpin[1]->setValue(PEUnits::pxToUnits(b.y(), unit));
            m_posSpin[2]->setValue(PEUnits::pxToUnits(b.width(), unit));
            m_posSpin[3]->setValue(PEUnits::pxToUnits(b.height(), unit));
            m_posSpin[2]->setEnabled(resizable);
            m_posSpin[3]->setEnabled(resizable);
            m_posGroup->setVisible(true);
        };
        connect(m_editor, &PESvgEditor::selectionResized, this, seedPosFields);
        connect(m_editor, &PESvgEditor::unitsChanged, this, [seedPosFields](const QString &) { seedPosFields(); });
        // elementSelected is connected above (text group); reseed the position fields off the same signal.
        connect(m_editor, &PESvgEditor::elementSelected, this, [seedPosFields](const QString &) { seedPosFields(); });

        m_partsRoot  = defaultPartsRoot();
        m_svgDirRoot = m_partsRoot + "/svg/core";
        m_fzpDir     = m_partsRoot.isEmpty() ? QDir::homePath() : m_partsRoot + "/core";
        if (m_partsRoot.isEmpty())
            statusBar()->showMessage(tr("No parts library found near %1 — use File ▸ Open to locate a .fzp")
                                         .arg(QCoreApplication::applicationDirPath()));

    }

    bool openPart(const QString & fzpPath) {
        m_currentFzp = fzpPath;
        return loadFzp(fzpPath, m_activeView);
    }

    // On close, if there are unsaved edits, offer Save / Discard / Cancel. Save writes to the current path
    // (or prompts Save As when there is none); Cancel aborts the close.
    void closeEvent(QCloseEvent * ev) override {
        if (!m_dirty) { ev->accept(); return; }
        const auto r = QMessageBox::question(this, tr("Unsaved changes"),
            tr("You have unsaved changes. Save before closing?"),
            QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Save);
        if (r == QMessageBox::Cancel) { ev->ignore(); return; }
        if (r == QMessageBox::Save) {
            const QString cur = m_editor->currentFilepath();
            const QString start = cur.isEmpty() ? m_svgDirRoot : cur;
            const QString path = cur.isEmpty()
                ? QFileDialog::getSaveFileName(this, tr("Save SVG"), start, tr("SVG files (*.svg)"))
                : cur;
            if (path.isEmpty() || !m_editor->saveToPath(path)) { ev->ignore(); return; }  // cancel/failed -> stay open
        }
        ev->accept();
    }

    // Switch the active view by name (pcb|breadboard|schematic) and reload the current part. Used by
    // the headless capture path (argv[2]) so each view's sole-render can be captured.
    // Apply an absolute scale (the capture hook's PED_ZOOM), centred.
    void applyZoom(qreal scale) {
        m_editor->setZoom(scale, m_editor->sceneCentreForZoom());
        updateZoomTitle();
    }

    void zoomBy(qreal factor) {
        m_editor->zoomBy(factor, m_editor->sceneCentreForZoom());
        updateZoomTitle();
    }

    // Show the scale in the title so a headless capture and a human see the same number, and so a
    // zoomed capture is self-describing rather than a mystery screenshot.
    void updateZoomTitle() {
        setWindowTitle(QStringLiteral("%1  [%2%]").arg(m_titleBase)
                           .arg(qRound(m_editor->zoom() * 100.0)));
    }

    void applyViewName(const QString & name) {
        PESvgPartLoader::View v = m_activeView;
        const QString n = name.toLower();
        bool matched = true;
        if (n == "pcb") v = PESvgPartLoader::PcbView;
        else if (n == "breadboard") v = PESvgPartLoader::BreadboardView;
        else if (n == "schematic") v = PESvgPartLoader::SchematicView;
        else if (n == "icon") v = PESvgPartLoader::IconView;
        else matched = false;

        // An unknown view name must say so. Silently keeping the current view is how this function made a
        // capture of the PCB tab get labelled "icon" -- every measurement taken from it looked plausible
        // and every one of them was the wrong view. Same for an unsupported name on the command line.
        if (!matched) {
            statusBar()->showMessage(tr("Unknown view '%1' -- keeping the %2 view open")
                                         .arg(name, viewName(v)));
            return;
        }

        m_activeView = v;
        if (!m_currentFzp.isEmpty()) loadFzp(m_currentFzp, v);
    }

    bool openSvg(const QString & svgPath) {
        QFile f(svgPath);
        if (!f.open(QIODevice::ReadOnly)) {
            statusBar()->showMessage(tr("Cannot open: %1").arg(svgPath));
            return false;
        }
        QDomDocument doc;
        if (!doc.setContent(&f)) {
            statusBar()->showMessage(tr("Cannot parse: %1").arg(svgPath));
            return false;
        }
        f.close();
        m_currentFzp.clear();
        m_editor->setFilepath(svgPath);
        m_editor->setVisibleLayers(QStringList());
        m_editor->setDocument(doc, QFileInfo(svgPath).fileName());
        m_titleBase = tr("PEditor — %1").arg(QFileInfo(svgPath).fileName());
        m_dirty = false;
        updateTitle();
        statusBar()->showMessage(tr("Loaded raw SVG %1 (no part context, no colourisation). Click a shape to select, drag to move, Ctrl+Z to undo.").arg(QFileInfo(svgPath).fileName()));
        return true;
    }

private:
    bool loadFzp(const QString & fzpPath, PESvgPartLoader::View view) {
        const auto r = PESvgPartLoader::loadPart(fzpPath, view, m_svgDirRoot);
        if (!r.ok) {
            statusBar()->showMessage(r.error);
            return false;
        }
        m_editor->setFilepath(r.svgPath);
        m_editor->setVisibleLayers(r.visibleLayers);
        m_editor->setDocument(r.document, r.svgLabel);
        const QString title = r.title.isEmpty() ? QFileInfo(fzpPath).completeBaseName() : r.title;
        m_titleBase = tr("PEditor — %1 [%2]").arg(title, viewName(view));
        m_dirty = false;
        updateTitle();
        statusBar()->showMessage(tr("%1 — %2 (%3). Click a shape to select, drag to move, Ctrl+Z to undo.")
            .arg(title, r.svgLabel, viewName(view)));
        return true;
    }

    // Drive the editor's save. Returns true on success (PESvgEditor clears dirty and re-emits dirtyChanged,
    // which updates the title). On an empty path or a write failure it reports and returns false.
    bool saveDocument(const QString & path) {
        if (path.isEmpty()) {
            statusBar()->showMessage(tr("Nothing to save (no file open)"));
            return false;
        }
        if (!m_editor->saveToPath(path)) {
            statusBar()->showMessage(tr("Save failed: %1").arg(path));
            return false;
        }
        return true;
    }

    void updateTitle() {
        setWindowTitle(m_dirty ? tr("%1 *").arg(m_titleBase) : m_titleBase);
    }


    void openPartDialog() {
        const QString path = QFileDialog::getOpenFileName(
            this, tr("Open Part"), m_fzpDir, tr("Fritzing parts (*.fzp)"));
        if (!path.isEmpty()) openPart(path);
    }
    void openSvgDialog() {
        const QString path = QFileDialog::getOpenFileName(
            this, tr("Open SVG"), m_svgDirRoot, tr("SVG files (*.svg)"));
        if (!path.isEmpty()) openSvg(path);
    }

    static QString viewName(PESvgPartLoader::View v) {
        switch (v) {
            case PESvgPartLoader::PcbView:        return QStringLiteral("PCB");
            case PESvgPartLoader::BreadboardView: return QStringLiteral("Breadboard");
            case PESvgPartLoader::SchematicView:  return QStringLiteral("Schematic");
            case PESvgPartLoader::IconView:       return QStringLiteral("Icon");
        }
        return QStringLiteral("PCB");
    }

    // Locate the bundled parts tree by walking up from both the executable and the current
    // directory. A directory is a parts root iff it contains BOTH core/ (the .fzp files) and
    // svg/core/ (the svgs the fzps reference). Returns empty only if nothing matches, so callers
    // get a truthful "not found" instead of a bogus path that produces a confusing load error.
    static bool isPartsRoot(const QString & d) {
        return QFileInfo::exists(d + "/core") && QFileInfo::exists(d + "/svg/core");
    }
    static QString searchUp(const QString & start) {
        QDir d(start);
        for (int i = 0; i < 8 && d.exists(); ++i) {
            const QString cand = d.absolutePath();
            if (isPartsRoot(cand + "/fritzing-parts")) return cand + "/fritzing-parts";
            if (isPartsRoot(cand + "/parts")) return cand + "/parts";
            if (isPartsRoot(cand)) return cand;   // cwd already IS a parts checkout
            if (!d.cdUp()) break;
        }
        return QString();
    }
    static QString defaultPartsRoot() {
        const QString appDir = QCoreApplication::applicationDirPath();
        // searchUp first checks each ancestor + "/fritzing-parts", so an ancestor of the repo root
        // is fine; checking isPartsRoot(ancestor) itself catches "cwd is the parts dir".
        QString root = searchUp(appDir);
        if (root.isEmpty()) root = searchUp(QDir::currentPath());
        return root; // may be empty; loadFzp/openPart report it via the loader error
    }

    PESvgEditor * m_editor = nullptr;
    QAction * m_undoAct = nullptr;
    QAction * m_redoAct = nullptr;
    QString m_partsRoot;
    QString m_svgDirRoot;
    QString m_fzpDir;
    QString m_currentFzp;
    QString m_titleBase;
    bool m_dirty = false;
    // Text/label editing chrome (content/size/face), shown only for a <text> selection.
    QWidget * m_textGroup = nullptr;
    QLineEdit * m_textContent = nullptr;
    QDoubleSpinBox * m_fontSizeSpin = nullptr;
    QFontComboBox * m_fontFamily = nullptr;
    // Measurement M1: numeric X/Y/W/H entry (mirrors the app shell; 0=X 1=Y 2=W 3=H).
    QWidget * m_posGroup = nullptr;
    QDoubleSpinBox * m_posSpin[4] = { nullptr, nullptr, nullptr, nullptr };
    PESvgPartLoader::View m_activeView = PESvgPartLoader::PcbView;
};

int main(int argc, char ** argv) {
    QApplication app(argc, argv);
    // Match the main application's QSettings scope. PEAlign/PEUnits read bare QSettings(), which resolves
    // against org/app -- so without this the standalone tool silently used a different settings file from
    // Fritzing, and any preference seeded for (or saved by) the app appeared to do nothing here. That
    // confusion is what made a grid-painting check read as a false negative.
    QCoreApplication::setOrganizationName(QStringLiteral("Fritzing"));
    QCoreApplication::setApplicationName(QStringLiteral("Fritzing"));
    EditorWindow win;
    win.resize(1100, 800);
    win.show();
    if (argc >= 2) {
        const QString a = QString::fromUtf8(argv[1]);
        if (a.endsWith(".fzp", Qt::CaseInsensitive)) win.openPart(a);
        else win.openSvg(a);
    }

    // Optional second arg selects the view to render (pcb|breadboard|schematic), used by the
    // headless capture hook so each view's sole-render can be eyeballed/diffed.
    if (argc >= 3) win.applyViewName(QString::fromUtf8(argv[2]));

    // Headless capture hook: when PED_SHOT is set, render the window to that PNG once it has been
    // mapped and painted, then quit. Lets the sole-renderer visual be diffed in CI without a human.
    //
    // PED_DRAG="px,py:mx,my" additionally drives one in-progress drag through the controller before the
    // capture, so the R3 snap guide chrome (a guide line that only exists while a drag is live) can be
    // eyeballed and diffed too. It goes through the SAME handlePress/handleMove entry points the mouse
    // path uses -- it is not a drawing shortcut -- so what the PNG shows is the real snap state. Coordinates
    // are SCENE (svg user) units, which is what the controller speaks; the view's own transform maps them.
    // PED_ZOOM applies a scale before the capture, so "does the grid appear once zoomed" is measurable
    // headlessly instead of needing a hand on the mouse wheel.
    {
        bool ok = false;
        const double z = qEnvironmentVariable("PED_ZOOM").toDouble(&ok);
        if (ok && z > 0.0) {
            win.applyZoom(z);
        }
    }

    const QString shot = qEnvironmentVariable("PED_SHOT");
    if (!shot.isEmpty()) {
        const QString drag = qEnvironmentVariable("PED_DRAG");

        QTimer::singleShot(600, [&win, shot, drag]() {
            if (!drag.isEmpty()) win.driveDrag(drag);
            win.grab().save(shot);
            QCoreApplication::quit();
        });
    }
    const QString selectProbe = qEnvironmentVariable("PED_SELECT");
    if (!selectProbe.isEmpty()) {
        QTimer::singleShot(600, [&win, selectProbe]() {
            win.probeSelection(selectProbe);
            QCoreApplication::quit();
        });
    }
    return app.exec();
}


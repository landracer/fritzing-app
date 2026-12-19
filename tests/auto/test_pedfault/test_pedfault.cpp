#include <QtTest>

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QString>
#include <QStringList>
#include <QDomDocument>

/**
 * Tests for the Parts Editor's blank-launch default part and the fzp -> view-svg path math
 * (src/partseditor/pemainwindow.cpp).
 *
 * WHY A SUITE AT ALL: the Parts Editor used to refuse to open at all when launched with no palette item,
 * because its fallback moduleId ("generic_ic_dip_8_300mil") is not a moduleId in the bundled parts tree.
 * setInitialItem() returned false, MainWindow deleted the window silently, and the report came in as
 * "Metadata tab is blank / Icon tab is blank". Nothing was wrong with either tab -- nothing loaded. A
 * smoke test of the widget could never have caught that, because the widget was the one thing that was
 * fine; the bug is a string that has to agree with a library on disk, which is exactly what this suite
 * pins.
 *
 * PEMainWindow itself is not linked (see the .pro), so the default id is read out of its source text.
 * That is a deliberate trade: it keeps the test honest about the id actually in use while staying
 * headless and app-free. The cost is that it greps rather than calls -- acceptable for an id constant.
 *
 * The test class is declared in this .cpp, not a sibling header (see the .pro).
 */
class TestPEDefault : public QObject {
    Q_OBJECT

private slots:
    void defaultModuleIDIsDeclaredInMainWindow();
    void defaultModuleIDOwnsAFzpInTheBundledTree();
    void defaultPartResolvesAllFourViewSvgs();
    void removedDefaultIsGoneFromTheTree();
    void viewSvgPathMathIsFzpDirDotDotSvgFamily();

private:
    // The repo root, found by walking up from the test binary until a phoenix.pro shows up -- so the
    // suite passes from any build directory, which the out-of-tree build convention guarantees varies.
    static QDir repoRoot();
    static QString defaultModuleID();
    // The <layers image> shortPaths of one fzp, in view order; on any structural problem the list comes
    // back short/incomplete and errorOut explains why (see the definition for why not QVERIFY here).
    static QStringList viewImagePaths(const QString & fzpPath, QString * errorOut);
};

QDir TestPEDefault::repoRoot()
{
    // No QVERIFY*/QFAIL in here: those macros expand to a bare `return;`, which does not compile in a
    // non-void function (qtestcase.h:39 -- "return-statement with no value, in function returning 'QDir'").
    // Helpers that return a value record the problem and let the TEST slot assert on it.
    QDir d(QCoreApplication::applicationDirPath());
    for (int i = 0; i < 8 && !d.isRoot(); ++i) {
        if (QFileInfo::exists(d.absoluteFilePath("phoenix.pro"))) return d;
        if (!d.cdUp()) break;
    }
    return QDir();   // caller reports it
}

QString TestPEDefault::defaultModuleID()
{
    const QDir root = repoRoot();
    if (root.isEmpty()) return QString();
    QFile f(root.absoluteFilePath("src/partseditor/pemainwindow.cpp"));
    if (!f.open(QIODevice::ReadOnly)) return QString();
    const QString src = QString::fromUtf8(f.readAll());

    // The named constant, not the literal at the use site, because the constant is the single
    // declaration; matching a bare string literal would let a second, divergent literal slip in.
    const QRegularExpression re("kBlankLaunchDefaultModuleID\\[\\]\\s*=\\s*\"([^\"]+)\"");
    // An empty return means "the constant is gone", which the caller turns into a named failure. If the
    // constant is ever renamed, this test fails and points at the real question: does the NEW default
    // resolve all four views? Re-verify there, do not just retype the name here.
    const QRegularExpressionMatch m = re.match(src);
    return m.hasMatch() ? m.captured(1) : QString();
}

QStringList TestPEDefault::viewImagePaths(const QString & fzpPath, QString * errorOut)
{
    // Same constraint as repoRoot(): value-returning helpers cannot host QVERIFY*/QFAIL. Anything wrong
    // with the fzp is reported through errorOut and asserted by the slot, so a bad input still names
    // itself instead of silently yielding a short list that the "count == 4" check reports as a size bug.
    QStringList out;
    QFile f(fzpPath);
    if (!f.open(QIODevice::ReadOnly)) { if (errorOut) *errorOut = "cannot open " + fzpPath; return out; }
    QDomDocument doc;
    if (!doc.setContent(&f)) { if (errorOut) *errorOut = "unparsable fzp " + fzpPath; return out; }
    f.close();

    QDomElement views = doc.documentElement().firstChildElement("views");
    if (views.isNull()) { if (errorOut) *errorOut = fzpPath + " has no <views>"; return out; }
    // Iterated in document order on purpose: the assertion is about the views the part actually
    // advertises, so a part missing one must show up as a short list rather than be quietly skipped.
    for (QDomElement v = views.firstChildElement(); !v.isNull(); v = v.nextSiblingElement()) {
        QDomElement layers = v.firstChildElement("layers");
        if (layers.isNull()) { *errorOut = fzpPath + ": view '" + v.tagName() + "' has no <layers>"; return out; }
        const QString img = layers.attribute("image");
        if (img.isEmpty()) { *errorOut = fzpPath + ": view '" + v.tagName() + "' has an empty <layers image>"; return out; }
        out << img;
    }
    return out;
}

void TestPEDefault::defaultModuleIDIsDeclaredInMainWindow()
{
    const QString id = defaultModuleID();
    QVERIFY2(!id.isEmpty(), "blank-launch default moduleId is empty");
    // Guards the specific shape of the old bug: an id that looks like a filename/family path rather than
    // a moduleId tends to mean somebody pasted a path where an id belongs.
    QVERIFY2(!id.contains('/') && !id.endsWith(".fzp"),
             qPrintable(QStringLiteral("'%1' does not look like a moduleId").arg(id)));
}

void TestPEDefault::defaultModuleIDOwnsAFzpInTheBundledTree()
{
    const QDir root = repoRoot();
    const QString id = defaultModuleID();

    // retrieveModelPart() is a moduleID->record hash, so the fzp that DECLARES the id is the record.
    // Searching for the declaration (not the substring) is the whole point: the old id did appear in the
    // tree, but only inside OTHER parts' property lists, which is precisely what made it look present.
    QStringList owners;
    const QStringList families{ "core", "contrib", "user", "obsolete" };
    for (const QString & fam : families) {
        QDir d(root.absoluteFilePath("parts/" + fam));
        if (!d.exists()) continue;
        const QStringList entries = d.entryList({ "*.fzp" }, QDir::Files);
        for (const QString & e : entries) {
            QFile f(d.absoluteFilePath(e));
            if (!f.open(QIODevice::ReadOnly)) continue;
            const QString head = QString::fromUtf8(f.read(4096));
            f.close();
            if (head.contains(QStringLiteral("moduleId=\"%1\"").arg(id))) owners << d.absoluteFilePath(e);
        }
    }

    QVERIFY2(owners.count() == 1,
             qPrintable(QStringLiteral("blank-launch default '%1' should be declared by exactly one fzp, found %2%3")
                            .arg(id).arg(owners.count())
                            .arg(owners.isEmpty() ? QString() : QStringLiteral(" (%1)").arg(owners.join(", "))
)));
}

void TestPEDefault::defaultPartResolvesAllFourViewSvgs()
{
    const QDir root = repoRoot();
    const QString id = defaultModuleID();

    // Locate the owning fzp again (cheap) so the path math below uses the same inputs PEMainWindow uses.
    QString fzpPath;
    const QStringList families{ "core", "contrib", "user" };
    for (const QString & fam : families) {
        QDir d(root.absoluteFilePath("parts/" + fam));
        if (!d.exists()) continue;
        const QStringList entries = d.entryList({ "*.fzp" }, QDir::Files);
        for (const QString & e : entries) {
            QFile f(d.absoluteFilePath(e));
            if (!f.open(QIODevice::ReadOnly)) continue;
            const QString head = QString::fromUtf8(f.read(4096));
            f.close();
            if (head.contains(QStringLiteral("moduleId=\"%1\"").arg(id))) { fzpPath = d.absoluteFilePath(e); break; }
        }
        if (!fzpPath.isEmpty()) break;
    }
    QVERIFY2(!fzpPath.isEmpty(), qPrintable(QStringLiteral("default part '%1' has no fzp").arg(id)));

    QString vipErr;
    const QStringList images = viewImagePaths(fzpPath, &vipErr);
    QVERIFY2(vipErr.isEmpty(), qPrintable(vipErr));
    // Four is the number the Parts Editor gives tabs for (breadboard, schematic, pcb, icon). Fewer means
    // a blank tab by construction, which is the symptom this suite exists to keep dead.
    QVERIFY2(images.count() == 4,
             qPrintable(QStringLiteral("default part advertises %1 views, expected 4").arg(images.count())));

    // This is PEMainWindow::loadViewDocument's arithmetic, restated:
    //   <fzpDir>/../svg/<fzpDir.dirName()>/<layers image>
    // Reproducing it here (instead of calling it) is what makes the test fail when the CONVENTION breaks,
    // not only when the data does -- but it means the two must be kept in step if that math ever changes.
    QDir fzpDir(QFileInfo(fzpPath).absolutePath());
    QDir svgRoot(fzpDir.absolutePath() + "/../svg/" + fzpDir.dirName());
    for (const QString & img : images) {
        const QString full = svgRoot.absoluteFilePath(img);
        QVERIFY2(QFileInfo::exists(full),
                 qPrintable(QStringLiteral("default part '%1' view svg does not resolve: %2")
                                .arg(id, QDir::cleanPath(full))));
        // Present-but-empty would render a blank tab while satisfying exists(); that is the same user-visible
        // bug wearing a different hat, so require content.
        QVERIFY2(QFileInfo(full).size() > 64,
                 qPrintable(QStringLiteral("default part '%1' view svg is suspiciously small: %2")
                                .arg(id, QDir::cleanPath(full))));
    }
}

void TestPEDefault::removedDefaultIsGoneFromTheTree()
{
    // Locks in WHY the old default was wrong, so nobody "restores" it as a tidy-up: the id was never a
    // moduleId. If this starts passing, the library gained the part -- and this comment is now a lie, so
    // delete the case rather than let it rot into a green test that proves nothing.
    const QDir root = repoRoot();
    const QDir core(root.absoluteFilePath("parts/core"));
    QVERIFY(core.exists());
    const QStringList entries = core.entryList({ "*.fzp" }, QDir::Files);
    for (const QString & e : entries) {
        QFile f(core.absoluteFilePath(e));
        if (!f.open(QIODevice::ReadOnly)) continue;
        const QString head = QString::fromUtf8(f.read(4096));
        f.close();
        QVERIFY2(!head.contains("moduleId=\"generic_ic_dip_8_300mil\""),
                 qPrintable(QStringLiteral("%1 now declares the retired default; re-run "
                                           "defaultPartResolvesAllFourViewSvgs against it").arg(e)));
    }
}

void TestPEDefault::viewSvgPathMathIsFzpDirDotDotSvgFamily()
{
    // Sanity-check the convention itself against a second, independent part, so a convention change is
    // caught even if somebody points the default at a part that happens to ship its svgs somewhere else.
    const QDir root = repoRoot();
    QDir core(root.absoluteFilePath("parts/core"));
    QVERIFY(core.exists());
    QString vipErr;
    const QStringList images = viewImagePaths(core.absoluteFilePath("resistor.fzp"), &vipErr);
    QVERIFY2(vipErr.isEmpty(), qPrintable(vipErr));
    QVERIFY2(!images.isEmpty(), "resistor.fzp is missing from the bundled tree");
    QDir svgRoot(core.absolutePath() + "/../svg/" + core.dirName());
    for (const QString & img : images)
        QVERIFY2(QFileInfo::exists(svgRoot.absoluteFilePath(img)),
                 qPrintable(QStringLiteral("convention broken for resistor.fzp: %1").arg(img)));
}

QTEST_MAIN(TestPEDefault)
#include "test_pedfault.moc"

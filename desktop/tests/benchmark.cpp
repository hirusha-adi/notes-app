#include "editor/Editor.h"
#include "ui/Explorer.h"
#include "ui/Theme.h"
#include "ui/Window.h"
#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QSettings>
#include <QTemporaryDir>
#include <QTest>
#include <QTextStream>
#include <filesystem>

namespace {
void corpus(const QString &root) {
    const QString seed = QDir(root).filePath("Welcome.md");
    QByteArray paragraph =
        "# Field notes\n\nA few **observations** from today's walk by the river. "
        "Three swifts, a little egret and a heron.\n\n- [ ] Catalogue photographs\n\n";
    const auto megabyte = paragraph.repeated(1024 * 1024 / paragraph.size());
    QFile file(seed);
    if (!file.open(QIODevice::WriteOnly))
        qFatal("Cannot create benchmark file");
    for (int i = 0; i < 128; ++i)
        if (file.write(megabyte) != megabyte.size())
            qFatal("Cannot write benchmark file");
    file.close();
    // Separate directory entries without provisioning hundreds of GiB.
    // Use multiple seed inodes to stay below platform hard-link limits.
    for (int group = 0; group < 10; ++group) {
        const auto dir = QDir(root).filePath("Group " + QString::number(group));
        QDir().mkpath(dir);
        const auto base = QDir(dir).filePath("0.md");
        QFile sample(base);
        if (!sample.open(QIODevice::WriteOnly))
            qFatal("Cannot create group");
        for (int i = 0; i < 8; ++i)
            if (sample.write(megabyte) != megabyte.size())
                qFatal("Cannot write group");
        sample.close();
        for (int i = 1; i < 500; ++i) {
            const auto target = QDir(dir).filePath(QString::number(i) + ".md");
            std::error_code error;
            std::filesystem::create_hard_link(QFileInfo(base).filesystemFilePath(),
                                              QFileInfo(target).filesystemFilePath(), error);
            if (error)
                qFatal("This benchmark requires a temporary folder supporting hard links");
        }
    }
}

void memory() {
#ifdef Q_OS_LINUX
    QFile status("/proc/self/status");
    if (status.open(QIODevice::ReadOnly))
        for (const auto &line : status.readAll().split('\n'))
            if (line.startsWith("VmRSS:") || line.startsWith("RssAnon:"))
                QTextStream(stdout) << line.simplified() << Qt::endl;
#endif
}
double ms(const QElapsedTimer &timer) { return timer.nsecsElapsed() / 1000000.; }
} // namespace

int main(int argc, char **argv) {
    QTemporaryDir temp;
    if (!temp.isValid())
        return 1;
    corpus(temp.path());
    QElapsedTimer t;
    t.start();
    QApplication app(argc, argv);
    app.setOrganizationName("VesperTests");
    app.setApplicationName("VesperBenchmark");
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, temp.filePath(".config"));
    Ui::applyTheme();
    Window w(temp.path());
    w.show();
    while (!w.active() && t.elapsed() < 30000)
        app.processEvents();
    if (!w.active() || w.explorer()->notes().size() != 5001)
        return 1;
    w.repaint();
    app.processEvents();
    QTextStream(stdout) << "Startup through indexed workspace + painted first page (ms)  " << ms(t)
                        << Qt::endl;
    memory();
    if (argc > 1)
        w.grab().save(app.arguments()[1]);
    auto *pane = w.active();
    auto *edit = pane->editor();
    QList<double> samples;
    for (int i = 0; i < 100; ++i) {
        t.restart();
        QTest::keyClick(edit, Qt::Key_A);
        edit->viewport()->repaint();
        app.processEvents();
        samples << ms(t);
    }
    std::sort(samples.begin(), samples.end());
    QTextStream(stdout) << "Keystroke plus repaint median / p95 (ms)  " << samples[50] << " / "
                        << samples[94] << Qt::endl;
    t.restart();
    if (!pane->flush())
        return 1;
    QTextStream(stdout) << "Flush first page with local history and atomic replacement (ms)  " << ms(t)
                        << Qt::endl;
    t.restart();
    pane->navigate(true);
    app.processEvents();
    w.repaint();
    QTextStream(stdout) << "Navigate one section (ms)  " << ms(t) << Qt::endl;
    t.restart();
    pane->setMode(NotePane::Read);
    app.processEvents();
    w.repaint();
    QTextStream(stdout) << "Switch to reading view (ms)  " << ms(t) << Qt::endl;
    memory();
    return w.close() ? 0 : 1;
}

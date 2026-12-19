#include "CalcFileModel.h"
#include "FileChecksum.h"
#include "KeyTranslate.h"
#include "LocalFileModel.h"
#include "TiBridge.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QtTest>

class TestWebtilp : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase()
    {
        qputenv("WEBTILP_MOCK", "1");
    }

    void detectsTiNamesAndHeaders()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());

        const QString program = dir.filePath(QStringLiteral("GAME.8xp"));
        QFile programFile(program);
        QVERIFY(programFile.open(QIODevice::WriteOnly));
        programFile.write("not a header, suffix is enough\n");
        programFile.close();

        const QString plain = dir.filePath(QStringLiteral("notes.txt"));
        QFile plainFile(plain);
        QVERIFY(plainFile.open(QIODevice::WriteOnly));
        plainFile.write("plain text\n");
        plainFile.close();

        const QString headerOnly = dir.filePath(QStringLiteral("CE2048"));
        QFile headerFile(headerOnly);
        QVERIFY(headerFile.open(QIODevice::WriteOnly));
        headerFile.write("**TI83F*");
        headerFile.write(QByteArray(16, '\0'));
        headerFile.close();

        LocalFileModel model;
        model.setFolder(dir.path());
        const int programRow = model.rowForPath(program);
        const int plainRow = model.rowForPath(plain);
        const int headerRow = model.rowForPath(headerOnly);
        QVERIFY(programRow >= 0);
        QVERIFY(plainRow >= 0);
        QVERIFY(headerRow >= 0);
        QVERIFY(model.isTiFileAt(programRow));
        QVERIFY(!model.isTiFileAt(plainRow));
        QVERIFY(model.isTiFileAt(headerRow));
        QCOMPARE(model.data(model.index(headerRow), LocalFileModel::TypeLabelRole).toString(),
                 QStringLiteral("TI"));
    }

    void sortsLocalAndCalculatorLists()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        auto writeFile = [&](const QString &name, const QByteArray &body) {
            QFile file(dir.filePath(name));
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write(body);
        };
        writeFile(QStringLiteral("b.8xp"), QByteArray(30, 'b'));
        writeFile(QStringLiteral("a.txt"), QByteArray(10, 'a'));
        QVERIFY(QDir(dir.path()).mkdir(QStringLiteral("folder")));

        LocalFileModel local;
        local.setFolder(dir.path());
        local.setSortKey(QStringLiteral("name"));
        local.setSortDescending(false);
        QCOMPARE(local.data(local.index(0), LocalFileModel::NameRole).toString(), QStringLiteral(".."));
        QCOMPARE(local.data(local.index(1), LocalFileModel::NameRole).toString(), QStringLiteral("folder"));

        local.setSortKey(QStringLiteral("size"));
        QStringList files;
        for (int row = 0; row < local.rowCount(); ++row) {
            if (!local.isDirAt(row)) {
                files << local.data(local.index(row), LocalFileModel::NameRole).toString();
            }
        }
        QCOMPARE(files, QStringList({QStringLiteral("a.txt"), QStringLiteral("b.8xp")}));

        CalcFileModel calc;
        CalcFileEntry small;
        small.name = QStringLiteral("ZETA");
        small.type = QStringLiteral("PRGM");
        small.size = 10;
        CalcFileEntry large;
        large.name = QStringLiteral("ALPHA");
        large.type = QStringLiteral("AppVar");
        large.size = 40;
        calc.setEntries({small, large});
        calc.setSortKey(QStringLiteral("size"));
        calc.setSortDescending(true);
        QCOMPARE(calc.entryAt(0).name, QStringLiteral("ALPHA"));
        QCOMPARE(calc.entryAt(1).name, QStringLiteral("ZETA"));
        calc.setSortKey(QStringLiteral("name"));
        calc.setSortDescending(false);
        QCOMPARE(calc.entryAt(0).name, QStringLiteral("ALPHA"));
        QCOMPARE(calc.entryAt(1).name, QStringLiteral("ZETA"));
    }

    void translatesModifierKeys()
    {
        KeyTranslate keys;
        QCOMPARE(keys.translate(0x80, 0x36, 0xCB, false, false), 0x80);
        QCOMPARE(keys.translate(0x80, 0x36, 0xCB, true, false), 0x36);
        QCOMPARE(keys.translate(0x32, 0x33, 0x9A, false, true), 0x9A);
        QCOMPARE(keys.translate(0x80, 0x36, 0xCB, true, true), 0x36);
        QCOMPARE(keys.translate(0x05, 0, 0, false, true), 0x05);
        QCOMPARE(keys.pcDigit(1, false, false), 0x8F);
        QCOMPARE(keys.pcDigit(1, true, false), 0xF3);
        QCOMPARE(keys.pcDigit(0, false, true), 0x99);
        QCOMPARE(keys.pcBackspace(false), 0x0A);
        QCOMPARE(keys.pcBackspace(true), 0x0B);
    }

    void checksSha256Sidecars()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.filePath(QStringLiteral("payload.txt"));
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("abc");
        file.close();

        QCOMPARE(sha256File(path),
                 QStringLiteral("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));

        const QString sidecar = path + QStringLiteral(".sha256");
        QFile checksum(sidecar);
        QVERIFY(checksum.open(QIODevice::WriteOnly | QIODevice::Text));
        checksum.write("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad  payload.txt\n");
        checksum.close();
        QVERIFY(checksumFileMatches(path, sidecar));

        QVERIFY(checksum.open(QIODevice::WriteOnly | QIODevice::Text | QIODevice::Truncate));
        checksum.write("0000000000000000000000000000000000000000000000000000000000000000  payload.txt\n");
        checksum.close();
        QVERIFY(!checksumFileMatches(path, sidecar));
    }

    void handlesLocalPaths()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString child = dir.filePath(QStringLiteral("nav-child"));
        QVERIFY(QDir().mkpath(child));

        LocalFileModel model;
        model.setFolder(dir.path());
        QCOMPARE(model.folder(), QDir(dir.path()).absolutePath());
        QCOMPARE(model.parentOf(child), QDir(dir.path()).absolutePath());
        QVERIFY(model.isExistingDir(child));
        QVERIFY(model.isExistingDir(QStringLiteral("~")));
        QVERIFY(!model.isExistingDir(dir.filePath(QStringLiteral("missing"))));
        QVERIFY(model.directoriesAt(dir.path()).contains(QDir(child).absolutePath()));

        model.setFolder(QStringLiteral("~/"));
        QCOMPARE(model.folder(), QDir::homePath());
        model.setFolder(dir.path());

        TiBridge bridge;
        QVERIFY(bridge.setLocalFolder(child));
        QCOMPARE(bridge.localFiles()->folder(), QDir(child).absolutePath());
        QVERIFY(bridge.goUpLocalFolder());
        QCOMPARE(bridge.localFiles()->folder(), QDir(dir.path()).absolutePath());
        QVERIFY(!bridge.setLocalFolder(dir.filePath(QStringLiteral("missing"))));
        QVERIFY(bridge.lastError().contains(QStringLiteral("not a folder")));
    }

    void keepsSendCompleteProgressText()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.filePath(QStringLiteral("CE2048.8xp"));
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("**TI83F*");
        file.write(QByteArray(16, '\0'));
        file.close();

        TiBridge bridge;
        bridge.enableMockPreview();
        QVERIFY(bridge.connected());
        bridge.setTransferFolder(dir.path());
        bridge.sendLocalPath(path);
        QVERIFY2(bridge.lastError().isEmpty(), qPrintable(bridge.lastError()));
        QCOMPARE(bridge.progressText(), QStringLiteral("Send complete"));
        QVERIFY(!bridge.progressText().startsWith(QStringLiteral("Parsing ")));
    }
};

QTEST_MAIN(TestWebtilp)
#include "TestWebtilp.moc"
